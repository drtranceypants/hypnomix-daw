/*
 * Copyright (C) 2026 Frank Povazanj <frank.povazanj@gmail.com>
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
#include <atomic>
#include <cctype>
#include <chrono>
#include <climits>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <cairo.h>
#include <cairomm/context.h>
#include <cairomm/surface.h>
#include <pangomm/init.h>
#include <pangomm/layout.h>
#include <pango/pangocairo.h>

#include "ardour/luaproc.h"
#include "lua/luastate.h"
#include "LuaBridge/LuaBridge.h"
#include <iomanip>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <vector>

#include <functional>
#include <limits>

#include <glib/gstdio.h>
#include <glibmm/fileutils.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>

#include "pbd/compose.h"

#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>

#include "pbd/basename.h"
#include "pbd/controllable.h"
#include "pbd/enumwriter.h"
#include "pbd/error.h"
#include "pbd/event_loop.h"
#include "pbd/id.h"
#include "pbd/memento_command.h"
#include "pbd/pthread_utils.h"
#include "pbd/stateful_diff_command.h"
#include "pbd/xml++.h"
#include "ardour/uri_map.h"
#include "ardour/variant.h"
#include "ardour/monitor_control.h"
#include "ardour/macro_bank.h"
#include "ardour/lv2_plugin.h"

#include "ardour/amp.h"
#include "ardour/control_protocol_manager.h" /* Hypnomix: MIDI map */
#include "control_protocol/control_protocol.h"
#include "ardour/audio_track.h"
#include "ardour/audiofilesource.h"
#include "ardour/automation_list.h"
#include "ardour/automation_control.h" /* Hypnomix: automation tools */
#include "ardour/capturing_processor.h"
#include "ardour/audio_backend.h"
#include "ardour/reverse.h"            /* Hypnomix: region edits */
#include "ardour/export_analysis.h"
#include "ardour/export_channel_configuration.h"
#include "ardour/export_filename.h"
#include "ardour/export_format_specification.h"
#include "ardour/export_handler.h"
#include "ardour/export_preset.h"
#include "ardour/export_profile_manager.h"
#include "ardour/export_status.h"
#include "ardour/export_timespan.h"
#include "ardour/audioengine.h"
#include "ardour/session_event.h"
#include "ardour/file_source.h"
#include "ardour/filename_extensions.h"
#include "ardour/import_status.h"
#include "ardour/interthread_info.h"  /* Hypnomix: track freeze */
#include "ardour/meter.h"
#include "ardour/operations.h"
#include "ardour/smf_source.h"
#include "ardour/source_factory.h"
#include "ardour/template_utils.h" /* Hypnomix: session files and templates */
#include "ardour/utils.h"
#include "ardour/audio_track.h"
#include "ardour/audioregion.h"
#include "ardour/region_fx_plugin.h"
#include "ardour/delayline.h"
#include "ardour/dB.h"
#include "ardour/internal_send.h"
#include "ardour/location.h"
#include "ardour/midi_model.h"
#include "ardour/midi_patch_manager.h" /* Hypnomix: instrument tracks and SF2 */
#include "ardour/async_midi_port.h" /* Hypnomix: virtual keyboard */
#include "ardour/midi_region.h"
#include "ardour/midi_source.h"
#include "ardour/midi_track.h"
#include "ardour/midi_port.h"      /* Hypnomix: MIDI inputs and the monitor */
#include "ardour/midi_input_tap.h"
#include "ardour/midi_capture_ring.h"
#include "ardour/playlist_source.h"
#include "ardour/port_manager.h"
#include "ardour/async_midi_port.h"
#include "ardour/transport_master.h"
#include "ardour/transport_master_manager.h"
#include "hx_link.h"
#include "ardour/mpe.h"
#include "ardour/playlist.h"
#include "ardour/plugin.h"
#include "ardour/plugin_insert.h"
#ifdef LV2_SUPPORT
#include "ardour/uri_map.h"
#endif
#include "ardour/vca.h"         /* Hypnomix: VCA tools */
#include "ardour/vca_manager.h" /* Hypnomix: VCA tools */
#include "ardour/plugin_manager.h"
#include "ardour/presentation_info.h"
#include "ardour/processor.h"
#include "ardour/rc_configuration.h"
#include "ardour/region.h"
#include "ardour/region_factory.h"
#include "ardour/session_playlists.h" /* Hypnomix: ab_list */
#include "ardour/triggerbox.h"        /* Hypnomix: cue tools */
#include "ardour/region_warp.h"
#include "ardour/route.h"
#include "ardour/route_group.h"
#include "ardour/audio_port.h"
#include "ardour/port_set.h"
#include "ardour/send.h"
#include "ardour/solo_isolate_control.h"
#include "ardour/solo_safe_control.h"
#include "ardour/bundle.h"
#include "ardour/io.h"
#include "ardour/selection.h"
#include "ardour/session.h"
#include "ardour/session_event.h"
#include "ardour/source.h"
#include "ardour/stripable.h"
#include "ardour/take_comp.h"
#include "ardour/playlist_factory.h"
#include "ardour/session_playlists.h"
#include "ardour/tempo.h"
#include "ardour/track.h"
#include "pbd/control_math.h" /* Hypnomix: automation slope check */

#include "ardour/audio_port.h"
#include "ardour/export_channel.h"

#include <complex>
#include "hx_meters.h"
#include "hx_plugin_editor.h"
#include "mcp_http_server.h"

namespace pt = boost::property_tree;

using namespace ArdourSurface;

namespace
{

template <typename T>
static std::optional<T>
get_optional_std (const pt::ptree& tree, const std::string& path)
{
	const boost::optional<T> value = tree.get_optional<T> (path);
	if (value) {
		return *value;
	}
	return std::nullopt;
}

class ScopedInstrumentPromptDisable
{
public:
	ScopedInstrumentPromptDisable ()
		: _config (ARDOUR::Config)
		, _ask_replace (false)
		, _ask_setup (false)
		, _active (false)
	{
		if (!_config) {
			return;
		}

		_ask_replace = _config->get_ask_replace_instrument ();
		_ask_setup   = _config->get_ask_setup_instrument ();
		_config->set_ask_replace_instrument (false);
		_config->set_ask_setup_instrument (false);
		_active = true;
	}

	~ScopedInstrumentPromptDisable ()
	{
		if (!_active || !_config) {
			return;
		}
		_config->set_ask_replace_instrument (_ask_replace);
		_config->set_ask_setup_instrument (_ask_setup);
	}

private:
	ARDOUR::RCConfiguration* _config;
	bool                     _ask_replace;
	bool                     _ask_setup;
	bool                     _active;
};

static std::string
json_escape (const std::string& s)
{
	std::ostringstream o;

	for (std::string::const_iterator it = s.begin (); it != s.end (); ++it) {
		if (*it == '"' || *it == '\\' || ('\x00' <= *it && *it <= '\x1f')) {
			o << "\\u" << std::hex << std::setw (4) << std::setfill ('0') << static_cast<int> (*it);
		} else {
			o << *it;
		}
	}

	return o.str ();
}

static std::string
canonical_tool_name (std::string tool_name)
{
	static const struct {
		const char* alias;
		const char* canonical;
	} aliases[] = {
		{"transport/locate_sample", "transport/locate"},
		{"transport/locate_bbt", "transport/locate"},
		{"transport/loop_location_samples", "transport/loop_location"},
		{"transport/loop_location_bbt", "transport/loop_location"},
		{"markers/add_range_samples", "markers/add_range"},
		{"markers/add_range_bbt", "markers/add_range"},
		{"markers/set_auto_loop_samples", "markers/set_auto_loop"},
		{"markers/set_auto_loop_bbt", "markers/set_auto_loop"},
		{"markers/set_auto_punch_samples", "markers/set_auto_punch"},
		{"markers/set_auto_punch_bbt", "markers/set_auto_punch"},
		{"markers/delete_by_location_id", "markers/delete"},
		{"markers/delete_by_name", "markers/delete"},
		{"markers/rename_by_location_id", "markers/rename"},
		{"markers/rename_by_name", "markers/rename"},
		{"region/set_gain_linear", "region/set_gain"},
		{"region/set_gain_db", "region/set_gain"},
		{"region/resize_samples", "region/resize"},
		{"region/resize_bbt", "region/resize"},
		{"region/copy_to_sample", "region/copy"},
		{"region/copy_to_bbt", "region/copy"},
		{"region/copy_by_samples", "region/copy"},
		{"region/copy_by_beats", "region/copy"},
		{"region/move_to_sample", "region/move"},
		{"region/move_to_bbt", "region/move"},
		{"region/move_by_samples", "region/move"},
		{"region/move_by_beats", "region/move"},
		{"plugin/set_parameter_by_index_value", "plugin/set_parameter"},
		{"plugin/set_parameter_by_index_interface", "plugin/set_parameter"},
		{"plugin/set_parameter_by_control_value", "plugin/set_parameter"},
		{"plugin/set_parameter_by_control_interface", "plugin/set_parameter"},
		{"plugin/add_by_plugin_id", "plugin/add"},
		{"plugin/add_by_unique_id", "plugin/add"},
		{"track/set_send_level_position", "track/set_send_level"},
		{"track/set_send_level_db", "track/set_send_level"},
		{"track/set_fader_position", "track/set_fader"},
		{"track/set_fader_db", "track/set_fader"},
		{"midi_region/add_samples", "midi_region/add"},
		{"midi_region/add_bbt", "midi_region/add"},
		{"midi_note/add_region_beat", "midi_note/add"},
		{"midi_note/add_sample", "midi_note/add"},
		{"midi_note/add_bbt", "midi_note/add"},
		{"midi_note/import_json_into_region", "midi_note/import_json"},
		{"midi_note/import_json_to_new_region_samples", "midi_note/import_json"},
		{"midi_note/import_json_to_new_region_bbt", "midi_note/import_json"}
	};

	const struct {
		std::string operator() (const std::string& name) const
		{
			for (size_t i = 0; i < (sizeof (aliases) / sizeof (aliases[0])); ++i) {
				if (name == aliases[i].alias) {
					return aliases[i].canonical;
				}
			}

			return name;
		}
	} resolve_alias;

	/* Some MCP clients only support function-safe identifiers, so accept
	 * underscore and dotted aliases in addition to slash-delimited names.
	 */
	std::replace (tool_name.begin (), tool_name.end (), '.', '/');

	if (tool_name.find ('/') != std::string::npos) {
		return resolve_alias (tool_name);
	}

	static const char* known_groups[] = {
		"session",
		"transport",
		"markers",
		"tracks",
		"buses",
		"track",
		"region",
		"plugin",
		"midi_region",
		"midi_note",
		"meters",
		"export",
		"group", /* Hypnomix: group_create etc. */
		"cue",   /* Hypnomix: cue_list, cue_set_clip, ... */
		"scene", /* Hypnomix: scene_launch */
		"ab",         /* Hypnomix: ab_list, ab_use_playlist */
		"automation", /* Hypnomix: automation_list, automation_get, ... */
		"tempo",      /* Hypnomix: tempo_get_map, tempo_set_points, tempo_set_meter */
		"vca",         /* Hypnomix: vca_list, vca_create, vca_remove, ... */
		"macro",       /* Hypnomix: macro_list, macro_set, macro_map, macro_unmap */
		"rack",        /* Hypnomix: rack_create, rack_list, rack_set, rack_delete */
		"midi_virtual", /* Hypnomix: midi_virtual_note, midi_virtual_panic, midi_virtual_route */
		"midi_map"    /* Hypnomix: midi_map_learn_start, midi_map_list, ... */
	};

	for (size_t i = 0; i < (sizeof (known_groups) / sizeof (known_groups[0])); ++i) {
		const std::string group (known_groups[i]);
		const std::string prefix = group + "_";
		if (tool_name.size () <= prefix.size ()) {
			continue;
		}
		if (tool_name.compare (0, prefix.size (), prefix) == 0) {
			tool_name[group.size ()] = '/';
			return resolve_alias (tool_name);
		}
	}

	return resolve_alias (tool_name);
}

static bool
is_decimal_pbd_id_string (const std::string& s)
{
	if (s.empty ()) {
		return false;
	}

	for (std::string::const_iterator i = s.begin (); i != s.end (); ++i) {
		if (!std::isdigit ((unsigned char)*i)) {
			return false;
		}
	}

	return true;
}

static ARDOUR::Location*
location_by_mcp_id (ARDOUR::Locations& locations, const std::string& id)
{
	/* Defensive guard:
	 * PBD::ID(string) does not fail-closed on parse errors, so reject
	 * non-decimal MCP IDs before constructing an ID object.
	 */
	if (!is_decimal_pbd_id_string (id)) {
		return 0;
	}

	return locations.get_location_by_id (PBD::ID (id));
}

static std::shared_ptr<ARDOUR::Region>
region_by_mcp_id (const std::string& id)
{
	if (!is_decimal_pbd_id_string (id)) {
		return std::shared_ptr<ARDOUR::Region> ();
	}

	return ARDOUR::RegionFactory::region_by_id (PBD::ID (id));
}

static std::shared_ptr<ARDOUR::Route>
route_by_mcp_id (ARDOUR::Session& session, const std::string& id)
{
	if (!is_decimal_pbd_id_string (id)) {
		return std::shared_ptr<ARDOUR::Route> ();
	}

	return session.route_by_id (PBD::ID (id));
}

static bool
is_number_literal (const std::string& s)
{
	if (s.empty ()) {
		return false;
	}

	char* endptr = 0;
	std::strtod (s.c_str (), &endptr);
	return endptr && *endptr == '\0';
}

static int
clamp_debug_level (int level)
{
	if (level < 0) {
		return 0;
	}
	if (level > 2) {
		return 2;
	}
	return level;
}

static std::string
tool_result_with_structured_text_fallback (const std::string& result_json)
{
	/* Compatibility policy: whenever structuredContent is present, mirror it
	 * as serialized JSON in content[0].text for clients that ignore structure.
	 *
	 * This helper assumes the tool result shape used in this server:
	 * {"content":[...],"structuredContent":<json>}
	 */
	static const std::string     key     = "\"structuredContent\":";
	const std::string::size_type key_pos = result_json.find (key);
	if (key_pos == std::string::npos) {
		return result_json;
	}

	std::string::size_type obj_end = result_json.find_last_not_of (" \t\r\n");
	if (obj_end == std::string::npos || result_json[obj_end] != '}') {
		return result_json;
	}

	std::string::size_type value_start = key_pos + key.size ();
	while (value_start < result_json.size () && std::isspace ((unsigned char)result_json[value_start])) {
		++value_start;
	}
	if (value_start >= obj_end) {
		return result_json;
	}

	const std::string structured_json = result_json.substr (value_start, obj_end - value_start);
	return std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + json_escape (structured_json) + "\"}],\"structuredContent\":" + structured_json + "}";
}

static std::string
jsonrpc_id (const pt::ptree& root)
{
	boost::optional<const pt::ptree&> id_node = root.get_child_optional ("id");
	if (!id_node) {
		return "null";
	}

	if (!id_node->empty ()) {
		return "null";
	}

	std::string id = id_node->data ();
	if (id.empty () || id == "null") {
		return "null";
	}

	if (id == "true" || id == "false" || is_number_literal (id)) {
		return id;
	}

	return std::string ("\"") + json_escape (id) + "\"";
}

static bool
has_jsonrpc_id (const pt::ptree& root)
{
	return root.get_child_optional ("id").is_initialized ();
}

static std::string
jsonrpc_result (const std::string& id, const std::string& result_json)
{
	const std::string normalized_result_json = tool_result_with_structured_text_fallback (result_json);
	return std::string ("{\"jsonrpc\":\"2.0\",\"id\":") + id + ",\"result\":" + normalized_result_json + "}";
}

static std::string
jsonrpc_error (const std::string& id, int code, const std::string& message)
{
	std::ostringstream ss;
	ss << "{\"jsonrpc\":\"2.0\",\"id\":" << id << ",\"error\":{\"code\":" << code << ",\"message\":\""
	   << json_escape (message) << "\"}}";
	return ss.str ();
}

static std::string
transport_state_string (ARDOUR::Session& session)
{
	if (session.transport_locating ()) {
		return "locating";
	}

	if (session.transport_rolling ()) {
		return "rolling";
	}

	return "stopped";
}

static const char*
record_mode_string (ARDOUR::RecordMode mode)
{
	switch (mode) {
		case ARDOUR::RecLayered:
			return "layered";
		case ARDOUR::RecNonLayered:
			return "non_layered";
		case ARDOUR::RecSoundOnSound:
			return "sound_on_sound";
		default:
			return "layered";
	}
}

static const char*
hx_sync_source_name (ARDOUR::SyncSource s)
{
	switch (s) {
		case ARDOUR::MIDIClock:
			return "midi_clock";
		case ARDOUR::MTC:
			return "mtc";
		case ARDOUR::LTC:
			return "ltc";
		case ARDOUR::WallClock:
			return "wall_clock";
		case ARDOUR::Engine:
		default:
			return "internal";
	}
}

static bool hx_link_snapshot_if_enabled (double quantum, Hypnomix::LinkSnapshot& out);
static std::string
hx_click_state_fields_json (ARDOUR::Session& session)
{
	const bool     enabled     = ARDOUR::Config->get_clicking ();
	const ARDOUR::gain_t gain_lin = session.click_gain () ? session.click_gain ()->gain_control ()->get_value () : ARDOUR::Config->get_click_gain ();
	const double   gain_db     = gain_lin > 0.0 ? accurate_coefficient_to_dB (gain_lin) : -40.0;
	const bool     record_only = ARDOUR::Config->get_click_record_only ();
	const bool     emphasis    = ARDOUR::Config->get_use_click_emphasis ();
	const uint32_t ci_bars     = session.config.get_count_in ()
	                                 ? (session.config.get_count_in_bars () > 0 ? session.config.get_count_in_bars () : 2)
	                                 : 0;
	std::ostringstream ss;
	ss << ",\"clickEnabled\":" << (enabled ? "true" : "false")
	   << ",\"clickGainDb\":" << std::fixed << std::setprecision (2) << gain_db
	   << ",\"clickRecordOnly\":" << (record_only ? "true" : "false")
	   << ",\"clickEmphasis\":" << (emphasis ? "true" : "false")
	   << ",\"countInBars\":" << ci_bars;
	return ss.str ();
}

static std::string
transport_state_json (ARDOUR::Session& session)
{
	bool ext = session.config.get_external_sync ();
	std::string sync_source = "internal";
	bool locked = false;
	double bpm = 120.0;
	try {
		Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::fetch ());
		bpm = tmap->metric_at (Temporal::timepos_t (session.transport_sample ())).tempo ().quarter_notes_per_minute ();
	} catch (...) {
	}

	Hypnomix::LinkSnapshot lsnap;
	if (hx_link_snapshot_if_enabled (4.0, lsnap)) {
		sync_source = "link";
		ext = true;
		locked = false; /* Link follows tempo and start/stop; audio-thread phase chase is not yet implemented */
		if (lsnap.tempo > 0.0) {
			bpm = lsnap.tempo;
		}
	} else if (ext && ARDOUR::TransportMasterManager::exists ()) {
		auto cur = ARDOUR::TransportMasterManager::instance ().current ();
		if (cur) {
			sync_source = hx_sync_source_name (cur->type ());
			locked = cur->locked ();
			if (auto mc = std::dynamic_pointer_cast<ARDOUR::MIDIClock_TransportMaster> (cur)) {
				if (mc->bpm () > 0.0f) {
					bpm = mc->bpm ();
				}
			}
		}
	}

	std::ostringstream ss;
	ss << "{\"rolling\":" << (session.transport_rolling () ? "true" : "false")
	   << ",\"speed\":" << session.transport_speed ()
	   << ",\"sample\":" << session.transport_sample ()
	   << ",\"recordMode\":\"" << record_mode_string (session.config.get_record_mode ()) << "\""
	   << ",\"punchIn\":" << (session.config.get_punch_in () ? "true" : "false")
	   << ",\"punchOut\":" << (session.config.get_punch_out () ? "true" : "false")
	   << ",\"state\":\"" << transport_state_string (session) << "\""
	   << ",\"syncSource\":\"" << sync_source << "\""
	   << ",\"externalSync\":" << (ext ? "true" : "false")
	   << ",\"locked\":" << (locked ? "true" : "false")
	   << ",\"bpm\":" << bpm
	   << ",\"midiClockSend\":" << (ARDOUR::Config->get_send_midi_clock () ? "true" : "false")
	   << hx_click_state_fields_json (session) << "}";
	return ss.str ();
}

static const char*
record_state_string (ARDOUR::RecordState state)
{
	switch (state) {
		case ARDOUR::Disabled:
			return "disabled";
		case ARDOUR::Enabled:
			return "enabled";
		case ARDOUR::Recording:
			return "recording";
		default:
			return "unknown";
	}
}

static double
transport_tempo_bpm (ARDOUR::Session& session)
{
	try {
		Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::fetch ());
		return tmap->metric_at (Temporal::timepos_t (session.transport_sample ())).tempo ().quarter_notes_per_minute ();
	} catch (...) {
		return 120.0;
	}
}

static std::string
session_info_json (ARDOUR::Session& session)
{
	const char* solo_mode = "in_place";
	if (ARDOUR::Config->get_solo_control_is_listen_control ()) {
		solo_mode = (ARDOUR::Config->get_listen_position () == ARDOUR::PreFaderListen) ? "pre_fader" : "after_fader";
	}
	ARDOUR::AudioEngine* ae       = ARDOUR::AudioEngine::instance ();
	const uint32_t       buf_size = ae ? ae->samples_per_cycle () : 0;
	std::ostringstream   ss;
	ss << "{\"sessionName\":\"" << json_escape (session.name ()) << "\""
	   << ",\"sampleRate\":" << session.nominal_sample_rate ()
	   << ",\"buffer_size\":" << buf_size
	   << ",\"soloMode\":\"" << solo_mode << "\""
	   << ",\"monitorSection\":" << (session.monitor_out () ? "true" : "false")
	   << ",\"tempoBpm\":" << transport_tempo_bpm (session)
	   << ",\"transport\":" << transport_state_json (session)
	   << "}";
	return ss.str ();
}

static std::string
transport_state_json_at_sample (ARDOUR::Session& session, samplepos_t sample)
{
	std::ostringstream ss;
	ss << "{\"rolling\":" << (session.transport_rolling () ? "true" : "false")
	   << ",\"speed\":" << session.transport_speed ()
	   << ",\"sample\":" << sample
	   << ",\"state\":\"" << transport_state_string (session) << "\"}";
	return ss.str ();
}

static std::string
transport_state_json_override (ARDOUR::Session& session, samplepos_t sample, bool rolling, double speed, const char* state)
{
	std::ostringstream ss;
	ss << "{\"rolling\":" << (rolling ? "true" : "false")
	   << ",\"speed\":" << speed
	   << ",\"sample\":" << sample
	   << ",\"state\":\"" << state << "\"}";
	return ss.str ();
}

static std::string
quick_snapshot_name_localtime ()
{
	const std::time_t now = std::time (0);
	std::tm           tm_now;
#ifdef _WIN32
	localtime_s (&tm_now, &now);
#else
	localtime_r (&now, &tm_now);
#endif

	char buf[64];
	if (std::strftime (buf, sizeof (buf), "%Y-%m-%dT%H.%M.%S", &tm_now) == 0) {
		return "snapshot";
	}
	return std::string (buf);
}

static std::string
route_type_string (const std::shared_ptr<ARDOUR::Route>& route)
{
	if (!route) {
		return "route";
	}

	if (std::dynamic_pointer_cast<ARDOUR::MidiTrack> (route)) {
		return "midi_track";
	}
	if (std::dynamic_pointer_cast<ARDOUR::AudioTrack> (route)) {
		return "audio_track";
	}
	if (route->is_track ()) {
		return "track";
	}
	return "bus";
}

static std::string
tracks_list_json (ARDOUR::Session& session, bool include_hidden)
{
	std::shared_ptr<ARDOUR::RouteList const> routes = session.get_routes ();
	ARDOUR::RouteList                        sorted;

	if (routes) {
		sorted = *routes;
		sorted.sort (ARDOUR::Stripable::Sorter ());
	}

	std::ostringstream ss;
	ss << "{\"tracks\":[";

	bool first = true;
	for (ARDOUR::RouteList::const_iterator it = sorted.begin (); it != sorted.end (); ++it) {
		const std::shared_ptr<ARDOUR::Route>& route = *it;
		if (!route) {
			continue;
		}

		const bool hidden = route->is_hidden ();
		if (hidden && !include_hidden) {
			continue;
		}

		std::string type = route_type_string (route);

		if (!first) {
			ss << ",";
		}
		first = false;

		ss << "{\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
		   << ",\"name\":\"" << json_escape (route->name ()) << "\""
		   << ",\"type\":\"" << type << "\""
		   << ",\"trackNumber\":" << route->track_number ()
		   << ",\"presentationOrder\":" << route->presentation_info ().order ()
		   << ",\"hidden\":" << (hidden ? "true" : "false")
		   << "}";
	}

	ss << "]}";
	return ss.str ();
}

static std::string
tracks_list_text (ARDOUR::Session& session, bool include_hidden)
{
	std::shared_ptr<ARDOUR::RouteList const> routes = session.get_routes ();
	ARDOUR::RouteList                        sorted;

	if (routes) {
		sorted = *routes;
		sorted.sort (ARDOUR::Stripable::Sorter ());
	}

	std::ostringstream ss;
	int                count = 0;
	for (ARDOUR::RouteList::const_iterator it = sorted.begin (); it != sorted.end (); ++it) {
		const std::shared_ptr<ARDOUR::Route>& route = *it;
		if (!route) {
			continue;
		}
		if (route->is_hidden () && !include_hidden) {
			continue;
		}
		++count;
	}

	ss << "Tracks (" << count << "):";
	for (ARDOUR::RouteList::const_iterator it = sorted.begin (); it != sorted.end (); ++it) {
		const std::shared_ptr<ARDOUR::Route>& route = *it;
		if (!route) {
			continue;
		}
		if (route->is_hidden () && !include_hidden) {
			continue;
		}

		ss << "\n- " << route->name ()
		   << " (" << route_type_string (route)
		   << ", id " << route->id ().to_s ()
		   << ")";
	}

	return ss.str ();
}

static std::string
route_list_json (const ARDOUR::RouteList& routes)
{
	std::ostringstream ss;
	ss << "{\"count\":" << routes.size () << ",\"routes\":[";

	bool first = true;
	for (ARDOUR::RouteList::const_iterator it = routes.begin (); it != routes.end (); ++it) {
		const std::shared_ptr<ARDOUR::Route>& route = *it;
		if (!route) {
			continue;
		}

		if (!first) {
			ss << ",";
		}
		first = false;

		ss << "{\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
		   << ",\"name\":\"" << json_escape (route->name ()) << "\""
		   << ",\"type\":\"" << route_type_string (route) << "\""
		   << ",\"trackNumber\":" << route->track_number ()
		   << ",\"presentationOrder\":" << route->presentation_info ().order ()
		   << ",\"hidden\":" << (route->is_hidden () ? "true" : "false")
		   << "}";
	}

	ss << "]}";
	return ss.str ();
}

static std::string
marker_type_json (ARDOUR::Location::Flags flags)
{
	static const struct TypeName {
		const char* enum_name;
		const char* wire_name;
	} names[] = {
		{ "IsMark", "mark" },
		{ "IsHidden", "hidden" },
		{ "IsCueMarker", "cue" },
		{ "IsCDMarker", "cd" },
		{ "IsXrun", "xrun" },
		{ "IsSection", "section" },
		{ "IsScene", "scene" },
		{ "IsRangeMarker", "range" },
		{ "IsSessionRange", "session_range" },
		{ "IsAutoLoop", "auto_loop" },
		{ "IsAutoPunch", "auto_punch" },
		{ "IsClockOrigin", "clock_origin" },
		{ "IsSkip", "skip" }
	};

	const std::string  flags_text = enum_2_string (flags);
	std::ostringstream ss;
	ss << "[";

	bool   first = true;
	size_t start = 0;
	while (start < flags_text.size ()) {
		size_t comma = flags_text.find (',', start);
		if (comma == std::string::npos) {
			comma = flags_text.size ();
		}

		size_t token_begin = flags_text.find_first_not_of (" \t", start);
		size_t token_end   = comma;
		while (token_end > start && (flags_text[token_end - 1] == ' ' || flags_text[token_end - 1] == '\t')) {
			--token_end;
		}
		if (token_begin == std::string::npos || token_begin >= token_end) {
			start = comma + 1;
			continue;
		}

		std::string token = flags_text.substr (token_begin, token_end - token_begin);
		for (size_t i = 0; i < (sizeof (names) / sizeof (names[0])); ++i) {
			if (token == names[i].enum_name) {
				token = names[i].wire_name;
				break;
			}
		}

		if (!first) {
			ss << ",";
		}
		first = false;
		ss << "\"" << json_escape (token) << "\"";

		start = comma + 1;
	}

	ss << "]";
	return ss.str ();
}

static std::string
bbt_json_at_sample (samplepos_t sample)
{
	Temporal::BBT_Time bbt = Temporal::TempoMap::use ()->bbt_at (Temporal::timepos_t (sample));

	std::ostringstream text;
	text << bbt.bars << "|" << bbt.beats << "|" << bbt.ticks;

	std::ostringstream ss;
	ss << "{\"bars\":" << bbt.bars
	   << ",\"beats\":" << bbt.beats
	   << ",\"ticks\":" << bbt.ticks
	   << ",\"text\":\"" << text.str () << "\"}";
	return ss.str ();
}

static std::string
markers_list_json (ARDOUR::Session& session)
{
	/* Ensure this thread has a current tempo-map pointer for any beat->audio conversions. */
	Temporal::TempoMap::fetch ();

	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return "{\"markers\":[]}";
	}

	struct MarkerSnapshot {
		std::string             name;
		samplepos_t             entry_start_sample;
		samplepos_t             entry_end_sample;
		ARDOUR::Location::Flags flags;
		int32_t                 cue_id;
		bool                    have_cue;
		bool                    hidden;
		std::string             location_id;
		std::string             location_name;
		samplepos_t             location_start_sample;
		samplepos_t             location_end_sample;
		bool                    synthetic;
		bool                    boundary_start;
	};

	std::vector<MarkerSnapshot>           markers;
	const ARDOUR::Locations::LocationList location_list = locations->list ();
	for (ARDOUR::Locations::LocationList::const_iterator it = location_list.begin (); it != location_list.end (); ++it) {
		ARDOUR::Location* loc = *it;
		if (!loc) {
			continue;
		}

		const ARDOUR::Location::Flags flags        = loc->flags ();
		const std::string             name         = loc->name ();
		const samplepos_t             start_sample = loc->start_sample ();
		const samplepos_t             end_sample   = loc->end_sample ();
		const std::string             location_id  = loc->id ().to_s ();
		const bool                    have_cue     = loc->is_cue_marker ();
		const int32_t                 cue_id       = have_cue ? loc->cue_id () : 0;

		if (loc->is_session_range ()) {
			/* Match OSC behavior: expose session bounds as synthetic "start"/"end" markers. */
			MarkerSnapshot start_marker;
			start_marker.name                  = "start";
			start_marker.entry_start_sample    = start_sample;
			start_marker.entry_end_sample      = start_sample;
			start_marker.flags                 = flags;
			start_marker.cue_id                = 0;
			start_marker.have_cue              = false;
			start_marker.hidden                = false;
			start_marker.location_id           = location_id;
			start_marker.location_name         = name;
			start_marker.location_start_sample = start_sample;
			start_marker.location_end_sample   = end_sample;
			start_marker.synthetic             = true;
			start_marker.boundary_start        = true;
			markers.push_back (start_marker);

			MarkerSnapshot end_marker;
			end_marker.name                  = "end";
			end_marker.entry_start_sample    = end_sample;
			end_marker.entry_end_sample      = end_sample;
			end_marker.flags                 = flags;
			end_marker.cue_id                = 0;
			end_marker.have_cue              = false;
			end_marker.hidden                = false;
			end_marker.location_id           = location_id;
			end_marker.location_name         = name;
			end_marker.location_start_sample = start_sample;
			end_marker.location_end_sample   = end_sample;
			end_marker.synthetic             = true;
			end_marker.boundary_start        = false;
			markers.push_back (end_marker);
			continue;
		}

		if (!(loc->is_mark () || loc->is_range_marker () || loc->is_auto_loop () || loc->is_auto_punch ())) {
			continue;
		}

		MarkerSnapshot marker;
		marker.name                  = name;
		marker.entry_start_sample    = start_sample;
		marker.entry_end_sample      = end_sample;
		marker.flags                 = flags;
		marker.cue_id                = cue_id;
		marker.have_cue              = have_cue;
		marker.hidden                = loc->is_hidden ();
		marker.location_id           = location_id;
		marker.location_name         = name;
		marker.location_start_sample = start_sample;
		marker.location_end_sample   = end_sample;
		marker.synthetic             = false;
		marker.boundary_start        = true;
		markers.push_back (marker);
	}

	std::sort (
	    markers.begin (),
	    markers.end (),
	    [] (const MarkerSnapshot& a, const MarkerSnapshot& b) {
		    if (a.entry_start_sample == b.entry_start_sample) {
			    return a.name < b.name;
		    }
		    return a.entry_start_sample < b.entry_start_sample;
	    });

	std::ostringstream ss;
	ss << "{\"markers\":[";

	bool first = true;
	for (size_t i = 0; i < markers.size (); ++i) {
		const MarkerSnapshot& marker = markers[i];
		if (!first) {
			ss << ",";
		}
		first = false;

		const bool        is_mark             = (marker.flags & ARDOUR::Location::IsMark) != 0;
		const bool        is_cue              = (marker.flags & ARDOUR::Location::IsCueMarker) != 0;
		const bool        is_cd               = (marker.flags & ARDOUR::Location::IsCDMarker) != 0;
		const bool        is_xrun             = (marker.flags & ARDOUR::Location::IsXrun) != 0;
		const bool        is_section          = (marker.flags & ARDOUR::Location::IsSection) != 0;
		const bool        is_scene            = (marker.flags & ARDOUR::Location::IsScene) != 0;
		const bool        is_range_marker     = (marker.flags & ARDOUR::Location::IsRangeMarker) != 0;
		const bool        is_session_range    = (marker.flags & ARDOUR::Location::IsSessionRange) != 0;
		const bool        is_auto_loop        = (marker.flags & ARDOUR::Location::IsAutoLoop) != 0;
		const bool        is_auto_punch       = (marker.flags & ARDOUR::Location::IsAutoPunch) != 0;
		const bool        is_clock_origin     = (marker.flags & ARDOUR::Location::IsClockOrigin) != 0;
		const bool        is_skip             = (marker.flags & ARDOUR::Location::IsSkip) != 0;
		const bool        is_range            = is_session_range || is_range_marker || is_auto_loop || is_auto_punch || is_cd;
		const samplepos_t entry_end_sample    = std::max (marker.entry_start_sample, marker.entry_end_sample);
		const int64_t     distance_from_start = (int64_t)marker.entry_start_sample - (int64_t)marker.location_start_sample;
		const std::string marker_bbt          = bbt_json_at_sample (marker.entry_start_sample);
		const std::string marker_end_bbt      = bbt_json_at_sample (entry_end_sample);
		const std::string location_start_bbt  = bbt_json_at_sample (marker.location_start_sample);
		const std::string location_end_bbt    = bbt_json_at_sample (marker.location_end_sample);

		ss << "{\"name\":\"" << json_escape (marker.name) << "\""
		   << ",\"label\":\"" << json_escape (marker.name) << "\""
		   << ",\"source\":\"" << (marker.synthetic ? "session_range_boundary" : "location") << "\""
		   << ",\"boundary\":\"" << (marker.synthetic ? (marker.boundary_start ? "start" : "end") : (is_range ? "range" : "point")) << "\""
		   << ",\"sortIndex\":" << i
		   << ",\"isSynthetic\":" << (marker.synthetic ? "true" : "false");

		ss << ",\"locationId\":\"" << json_escape (marker.location_id) << "\"";

		ss << ",\"locationName\":\"" << json_escape (marker.location_name) << "\""
		   << ",\"locationStartSample\":" << marker.location_start_sample
		   << ",\"locationEndSample\":" << marker.location_end_sample
		   << ",\"locationStartBbt\":" << location_start_bbt
		   << ",\"locationEndBbt\":" << location_end_bbt
		   << ",\"distanceFromLocationStartSamples\":" << distance_from_start
		   << ",\"startSample\":" << marker.entry_start_sample
		   << ",\"endSample\":" << entry_end_sample
		   << ",\"bbt\":" << marker_bbt
		   << ",\"endBbt\":" << marker_end_bbt
		   << ",\"lengthSamples\":" << (entry_end_sample - marker.entry_start_sample)
		   << ",\"isHidden\":" << (marker.hidden ? "true" : "false")
		   << ",\"isRange\":" << (is_range ? "true" : "false")
		   << ",\"flagBits\":" << (uint32_t)marker.flags
		   << ",\"isMark\":" << (is_mark ? "true" : "false")
		   << ",\"isCue\":" << (is_cue ? "true" : "false")
		   << ",\"isCD\":" << (is_cd ? "true" : "false")
		   << ",\"isXrun\":" << (is_xrun ? "true" : "false")
		   << ",\"isSection\":" << (is_section ? "true" : "false")
		   << ",\"isScene\":" << (is_scene ? "true" : "false")
		   << ",\"isRangeMarker\":" << (is_range_marker ? "true" : "false")
		   << ",\"isSessionRange\":" << (is_session_range ? "true" : "false")
		   << ",\"isAutoLoop\":" << (is_auto_loop ? "true" : "false")
		   << ",\"isAutoPunch\":" << (is_auto_punch ? "true" : "false")
		   << ",\"isClockOrigin\":" << (is_clock_origin ? "true" : "false")
		   << ",\"isSkip\":" << (is_skip ? "true" : "false")
		   << ",\"types\":" << marker_type_json (marker.flags);

		if (is_cue && marker.have_cue) {
			ss << ",\"cueId\":" << marker.cue_id;
		} else {
			ss << ",\"cueId\":null";
		}

		ss << "}";
	}

	ss << "]}";
	return ss.str ();
}

static std::string
marker_added_json (const ARDOUR::Location& location, bool used_default_name, const std::string& requested_name)
{
	const samplepos_t             sample = location.start_sample ();
	const ARDOUR::Location::Flags flags  = location.flags ();
	const std::string             bbt    = bbt_json_at_sample (sample);

	std::ostringstream ss;
	ss << "{\"locationId\":\"" << json_escape (location.id ().to_s ()) << "\""
	   << ",\"name\":\"" << json_escape (location.name ()) << "\""
	   << ",\"startSample\":" << sample
	   << ",\"endSample\":" << sample
	   << ",\"bbt\":" << bbt
	   << ",\"types\":" << marker_type_json (flags)
	   << ",\"usedDefaultName\":" << (used_default_name ? "true" : "false");

	if (requested_name.empty ()) {
		ss << ",\"requestedName\":null";
	} else {
		ss << ",\"requestedName\":\"" << json_escape (requested_name) << "\"";
	}

	ss << "}";
	return ss.str ();
}

static std::string
range_added_json (const ARDOUR::Location& location, bool used_default_name, const std::string& requested_name)
{
	const samplepos_t             start_sample = location.start_sample ();
	const samplepos_t             end_sample   = std::max (start_sample, location.end_sample ());
	const ARDOUR::Location::Flags flags        = location.flags ();
	const std::string             start_bbt    = bbt_json_at_sample (start_sample);
	const std::string             end_bbt      = bbt_json_at_sample (end_sample);

	std::ostringstream ss;
	ss << "{\"locationId\":\"" << json_escape (location.id ().to_s ()) << "\""
	   << ",\"name\":\"" << json_escape (location.name ()) << "\""
	   << ",\"startSample\":" << start_sample
	   << ",\"endSample\":" << end_sample
	   << ",\"startBbt\":" << start_bbt
	   << ",\"endBbt\":" << end_bbt
	   << ",\"lengthSamples\":" << (end_sample - start_sample)
	   << ",\"types\":" << marker_type_json (flags)
	   << ",\"usedDefaultName\":" << (used_default_name ? "true" : "false");

	if (requested_name.empty ()) {
		ss << ",\"requestedName\":null";
	} else {
		ss << ",\"requestedName\":\"" << json_escape (requested_name) << "\"";
	}

	ss << "}";
	return ss.str ();
}

static std::string
special_range_json (const ARDOUR::Location& location, const std::string& mode)
{
	const samplepos_t             start_sample = location.start_sample ();
	const samplepos_t             end_sample   = std::max (start_sample, location.end_sample ());
	const ARDOUR::Location::Flags flags        = location.flags ();
	const std::string             start_bbt    = bbt_json_at_sample (start_sample);
	const std::string             end_bbt      = bbt_json_at_sample (end_sample);
	const bool                    is_hidden    = location.is_hidden ();

	std::ostringstream ss;
	ss << "{\"mode\":\"" << json_escape (mode) << "\""
	   << ",\"locationId\":\"" << json_escape (location.id ().to_s ()) << "\""
	   << ",\"name\":\"" << json_escape (location.name ()) << "\""
	   << ",\"startSample\":" << start_sample
	   << ",\"endSample\":" << end_sample
	   << ",\"startBbt\":" << start_bbt
	   << ",\"endBbt\":" << end_bbt
	   << ",\"lengthSamples\":" << (end_sample - start_sample)
	   << ",\"isHidden\":" << (is_hidden ? "true" : "false")
	   << ",\"types\":" << marker_type_json (flags)
	   << "}";
	return ss.str ();
}

static bool
parse_bbt_target_sample (int bar, double beat, samplepos_t& target_sample, std::string& error)
{
	error.clear ();

	if (bar < 1 || !std::isfinite (beat) || beat < 1.0) {
		error = "Invalid bar/beat (expected: bar>=1, beat>=1.0)";
		return false;
	}

	int32_t whole_beats = (int32_t)std::floor (beat);
	double  fractional  = beat - (double)whole_beats;

	if (whole_beats < 1 || fractional < 0.0) {
		error = "Invalid beat value";
		return false;
	}

	int32_t ticks = (int32_t)std::llround (fractional * (double)Temporal::ticks_per_beat);
	if (ticks >= Temporal::ticks_per_beat) {
		ticks = 0;
		++whole_beats;
	}

	Temporal::BBT_Argument bbt ((int32_t)bar, whole_beats, ticks);
	target_sample = Temporal::TempoMap::use ()->sample_at (bbt);
	return true;
}

static std::string
marker_deleted_json (
    const std::string&      location_id,
    const std::string&      name,
    samplepos_t             start_sample,
    samplepos_t             end_sample,
    ARDOUR::Location::Flags flags)
{
	const samplepos_t safe_end_sample = std::max (start_sample, end_sample);
	const std::string start_bbt       = bbt_json_at_sample (start_sample);
	const std::string end_bbt         = bbt_json_at_sample (safe_end_sample);

	std::ostringstream ss;
	ss << "{\"locationId\":\"" << json_escape (location_id) << "\""
	   << ",\"name\":\"" << json_escape (name) << "\""
	   << ",\"startSample\":" << start_sample
	   << ",\"endSample\":" << safe_end_sample
	   << ",\"bbt\":" << start_bbt
	   << ",\"endBbt\":" << end_bbt
	   << ",\"lengthSamples\":" << (safe_end_sample - start_sample)
	   << ",\"types\":" << marker_type_json (flags)
	   << "}";
	return ss.str ();
}

static std::string
marker_renamed_json (
    const std::string&      location_id,
    const std::string&      old_name,
    const std::string&      new_name,
    samplepos_t             start_sample,
    samplepos_t             end_sample,
    ARDOUR::Location::Flags flags)
{
	const samplepos_t safe_end_sample = std::max (start_sample, end_sample);
	const std::string start_bbt       = bbt_json_at_sample (start_sample);
	const std::string end_bbt         = bbt_json_at_sample (safe_end_sample);

	std::ostringstream ss;
	ss << "{\"locationId\":\"" << json_escape (location_id) << "\""
	   << ",\"oldName\":\"" << json_escape (old_name) << "\""
	   << ",\"name\":\"" << json_escape (new_name) << "\""
	   << ",\"startSample\":" << start_sample
	   << ",\"endSample\":" << safe_end_sample
	   << ",\"bbt\":" << start_bbt
	   << ",\"endBbt\":" << end_bbt
	   << ",\"lengthSamples\":" << (safe_end_sample - start_sample)
	   << ",\"types\":" << marker_type_json (flags)
	   << "}";
	return ss.str ();
}

static bool
is_marker_or_range_location (const ARDOUR::Location& location)
{
	return location.is_mark () || location.is_range_marker ();
}

static ARDOUR::Location*
resolve_marker_location (
    ARDOUR::Locations&            locations,
    const std::string&            location_id,
    const std::string&            name,
    const std::optional<int64_t>& sample_opt,
    std::string&                  error)
{
	error.clear ();

	if (!location_id.empty ()) {
		ARDOUR::Location* by_id = location_by_mcp_id (locations, location_id);
		if (!by_id) {
			error = "Marker locationId not found";
			return 0;
		}
		if (!is_marker_or_range_location (*by_id)) {
			error = "Location is not a marker/range";
			return 0;
		}
		return by_id;
	}

	std::vector<ARDOUR::Location*>        candidates;
	const ARDOUR::Locations::LocationList list = locations.list ();
	for (ARDOUR::Locations::LocationList::const_iterator it = list.begin (); it != list.end (); ++it) {
		ARDOUR::Location* loc = *it;
		if (!loc || !is_marker_or_range_location (*loc)) {
			continue;
		}
		if (loc->name () != name) {
			continue;
		}
		if (sample_opt && loc->start_sample () != (samplepos_t)*sample_opt) {
			continue;
		}
		candidates.push_back (loc);
	}

	if (candidates.empty ()) {
		error = "Marker not found by name/sample";
		return 0;
	}
	if (candidates.size () > 1) {
		error = "Ambiguous marker name; provide locationId or sample";
		return 0;
	}

	return candidates[0];
}

static bool
parse_optional_bbt_target_sample (
    const pt::ptree&   root,
    const std::string& args_path,
    samplepos_t&       target_sample,
    bool&              have_target,
    std::string&       error)
{
	have_target = false;
	error.clear ();

	const std::optional<int>    bar_opt  = get_optional_std<int> (root, args_path + ".bar");
	const std::optional<double> beat_opt = get_optional_std<double> (root, args_path + ".beat");

	if ((bar_opt && !beat_opt) || (!bar_opt && beat_opt)) {
		error = "Provide both bar and beat, or neither";
		return false;
	}

	if (!bar_opt && !beat_opt) {
		return true;
	}

	const int    bar  = *bar_opt;
	const double beat = *beat_opt;
	if (!parse_bbt_target_sample (bar, beat, target_sample, error)) {
		return false;
	}

	have_target = true;
	return true;
}

static bool
parse_optional_timeline_boundary_sample (
    const pt::ptree&   root,
    const std::string& args_path,
    const std::string& sample_key,
    const std::string& bar_key,
    const std::string& beat_key,
    samplepos_t&       target_sample,
    bool&              have_target,
    std::string&       error)
{
	have_target = false;
	error.clear ();

	const std::optional<int64_t> sample_opt = get_optional_std<int64_t> (root, args_path + "." + sample_key);
	const std::optional<int>     bar_opt    = get_optional_std<int> (root, args_path + "." + bar_key);
	const std::optional<double>  beat_opt   = get_optional_std<double> (root, args_path + "." + beat_key);

	if ((bar_opt && !beat_opt) || (!bar_opt && beat_opt)) {
		error = std::string ("Provide both ") + bar_key + " and " + beat_key + ", or neither";
		return false;
	}

	if (sample_opt && (bar_opt || beat_opt)) {
		error = std::string ("Provide either ") + sample_key + " or " + bar_key + "+" + beat_key + ", not both";
		return false;
	}

	if (!sample_opt && !bar_opt && !beat_opt) {
		return true;
	}

	if (sample_opt) {
		if (*sample_opt < 0) {
			error = std::string ("Invalid ") + sample_key + " (expected >= 0)";
			return false;
		}
		target_sample = (samplepos_t)*sample_opt;
		have_target   = true;
		return true;
	}

	if (!parse_bbt_target_sample (*bar_opt, *beat_opt, target_sample, error)) {
		error = std::string ("Invalid ") + bar_key + "/" + beat_key + ": " + error;
		return false;
	}

	have_target = true;
	return true;
}

static bool
resolve_region_argument_or_selected_at_playhead (
    ARDOUR::Session&                 session,
    const pt::ptree&                 root,
    const std::string&               args_path,
    std::shared_ptr<ARDOUR::Region>& region,
    std::string&                     resolved_via,
    std::string&                     error)
{
	error.clear ();
	resolved_via.clear ();
	region.reset ();

	const std::string region_id = root.get<std::string> (args_path + ".regionId", "");
	if (!region_id.empty ()) {
		region = region_by_mcp_id (region_id);
		if (!region) {
			error = "regionId not found";
			return false;
		}
		resolved_via = "regionId";
		return true;
	}

	const std::shared_ptr<ARDOUR::Stripable> selected_stripable = session.selection ().first_selected_stripable ();
	if (!selected_stripable) {
		error = "Missing regionId and no selected track";
		return false;
	}

	const std::shared_ptr<ARDOUR::Route> selected_route = std::dynamic_pointer_cast<ARDOUR::Route> (selected_stripable);
	const std::shared_ptr<ARDOUR::Track> selected_track = std::dynamic_pointer_cast<ARDOUR::Track> (selected_route);
	if (!selected_track) {
		error = "Missing regionId and selected stripable is not a track";
		return false;
	}

	const std::shared_ptr<ARDOUR::Playlist> selected_playlist = selected_track->playlist ();
	if (!selected_playlist) {
		error = "Missing regionId and selected track has no playlist";
		return false;
	}

	const samplepos_t playhead_sample = session.transport_sample ();
	region                            = selected_playlist->top_unmuted_region_at (Temporal::timepos_t (playhead_sample));
	if (!region) {
		region = selected_playlist->top_region_at (Temporal::timepos_t (playhead_sample));
	}
	if (!region) {
		error = "Missing regionId and no region at playhead on selected track";
		return false;
	}

	resolved_via = "selectedTrackAtPlayhead";
	return true;
}

static bool
parse_range_endpoints (
    const pt::ptree&   root,
    const std::string& args_path,
    samplepos_t&       start_sample,
    samplepos_t&       end_sample,
    std::string&       error)
{
	error.clear ();
	start_sample = 0;
	end_sample   = 0;

	const std::optional<int64_t> start_sample_opt = get_optional_std<int64_t> (root, args_path + ".startSample");
	const std::optional<int64_t> end_sample_opt   = get_optional_std<int64_t> (root, args_path + ".endSample");
	const std::optional<int>     start_bar_opt    = get_optional_std<int> (root, args_path + ".startBar");
	const std::optional<double>  start_beat_opt   = get_optional_std<double> (root, args_path + ".startBeat");
	const std::optional<int>     end_bar_opt      = get_optional_std<int> (root, args_path + ".endBar");
	const std::optional<double>  end_beat_opt     = get_optional_std<double> (root, args_path + ".endBeat");

	if ((start_bar_opt && !start_beat_opt) || (!start_bar_opt && start_beat_opt)) {
		error = "Provide both startBar and startBeat, or neither";
		return false;
	}
	if ((end_bar_opt && !end_beat_opt) || (!end_bar_opt && end_beat_opt)) {
		error = "Provide both endBar and endBeat, or neither";
		return false;
	}
	if ((start_sample_opt && !end_sample_opt) || (!start_sample_opt && end_sample_opt)) {
		error = "Provide both startSample and endSample, or neither";
		return false;
	}

	const bool have_samples = start_sample_opt && end_sample_opt;
	const bool have_bbt     = start_bar_opt && start_beat_opt && end_bar_opt && end_beat_opt;

	if (have_samples && (start_bar_opt || start_beat_opt || end_bar_opt || end_beat_opt)) {
		error = "Provide either sample pair or bar+beat pair, not both";
		return false;
	}
	if (!have_samples && !have_bbt) {
		error = "Missing range endpoints (provide sample pair or bar+beat pair)";
		return false;
	}

	if (have_samples) {
		if (*start_sample_opt < 0 || *end_sample_opt < 0) {
			error = "Invalid sample (expected >= 0)";
			return false;
		}
		start_sample = (samplepos_t)*start_sample_opt;
		end_sample   = (samplepos_t)*end_sample_opt;
	} else {
		std::string bbt_error;
		if (!parse_bbt_target_sample (*start_bar_opt, *start_beat_opt, start_sample, bbt_error)) {
			error = std::string ("Invalid start ") + bbt_error;
			return false;
		}
		if (!parse_bbt_target_sample (*end_bar_opt, *end_beat_opt, end_sample, bbt_error)) {
			error = std::string ("Invalid end ") + bbt_error;
			return false;
		}
	}

	if (end_sample < start_sample) {
		error = "Invalid range: end before start";
		return false;
	}

	return true;
}

static std::string
midi_region_json (const std::shared_ptr<ARDOUR::Region>& region, const std::shared_ptr<ARDOUR::Track>& track)
{
	const samplepos_t start_sample = region->position_sample ();
	const samplepos_t end_sample   = start_sample + region->length_samples ();

	std::ostringstream ss;
	ss << "{\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
	   << ",\"name\":\"" << json_escape (region->name ()) << "\""
	   << ",\"type\":\"midi\""
	   << ",\"trackId\":\"" << json_escape (track->id ().to_s ()) << "\""
	   << ",\"trackName\":\"" << json_escape (track->name ()) << "\"";

	const std::shared_ptr<ARDOUR::Playlist> playlist = region->playlist ();
	if (playlist) {
		ss << ",\"playlistId\":\"" << json_escape (playlist->id ().to_s ()) << "\"";
	} else {
		ss << ",\"playlistId\":null";
	}

	ss << ",\"startSample\":" << start_sample
	   << ",\"endSample\":" << end_sample
	   << ",\"lengthSamples\":" << region->length_samples ()
	   << ",\"startBbt\":" << bbt_json_at_sample (start_sample)
	   << ",\"endBbt\":" << bbt_json_at_sample (end_sample)
	   << ",\"locked\":" << (region->locked () ? "true" : "false")
	   << ",\"positionLocked\":" << (region->position_locked () ? "true" : "false")
	   << "}";

	return ss.str ();
}

struct MidiJsonEventDef {
	int         bar;
	double      beat;
	int         tick;
	int         note;
	int         velocity;
	int         channel;
	double      length;
};

struct MidiJsonNoteDef {
	double start_quarters;
	double length_quarters;
	int    note;
	int    velocity;
	int    channel;
};

static bool
parse_time_signature (const std::string& sig, int& numerator, int& denominator)
{
	const std::string::size_type slash = sig.find ('/');
	if (slash == std::string::npos || slash == 0 || (slash + 1) >= sig.size ()) {
		return false;
	}

	const std::string num    = sig.substr (0, slash);
	const std::string den    = sig.substr (slash + 1);
	char*             endptr = 0;
	long              n      = std::strtol (num.c_str (), &endptr, 10);
	if (!endptr || *endptr != '\0') {
		return false;
	}
	endptr = 0;
	long d = std::strtol (den.c_str (), &endptr, 10);
	if (!endptr || *endptr != '\0') {
		return false;
	}

	if (n <= 0 || d <= 0 || n > 64 || d > 64) {
		return false;
	}

	numerator   = (int)n;
	denominator = (int)d;
	return true;
}

static std::string
json_string_array (const std::vector<std::string>& values)
{
	std::ostringstream ss;
	ss << "[";
	for (size_t i = 0; i < values.size (); ++i) {
		if (i > 0) {
			ss << ",";
		}
		ss << "\"" << json_escape (values[i]) << "\"";
	}
	ss << "]";
	return ss.str ();
}

static double
midi_json_event_quarters (const MidiJsonEventDef& e, int numerator, int denominator, int ticks_per_quarter)
{
	const double quarters_per_bar       = (double)numerator * (4.0 / (double)denominator);
	const double quarters_per_beat_unit = 4.0 / (double)denominator;
	return ((double)(e.bar - 1) * quarters_per_bar) + ((e.beat - 1.0) * quarters_per_beat_unit) + ((double)e.tick / (double)ticks_per_quarter);
}

static double
beats_to_double (const Temporal::Beats& beats)
{
	return beats.get_beats () + (beats.get_ticks () / (double)Temporal::ticks_per_beat);
}

static bool
quarters_to_midi_json_time (
    double quarters,
    int    time_sig_num,
    int    time_sig_den,
    int    ticks_per_quarter,
    int&   bar_out,
    int&   beat_out,
    int&   tick_out)
{
	if (!std::isfinite (quarters) || quarters < 0.0 || ticks_per_quarter <= 0 || time_sig_num <= 0 || time_sig_den <= 0) {
		return false;
	}

	const double quarters_per_bar       = (double)time_sig_num * (4.0 / (double)time_sig_den);
	const double quarters_per_beat_unit = 4.0 / (double)time_sig_den;
	if (!std::isfinite (quarters_per_bar) || quarters_per_bar <= 0.0 || !std::isfinite (quarters_per_beat_unit) || quarters_per_beat_unit <= 0.0) {
		return false;
	}

	const int ticks_per_beat_unit = std::max (1, (int)std::llround (quarters_per_beat_unit * (double)ticks_per_quarter));

	int    bar_index = (int)std::floor (quarters / quarters_per_bar);
	double in_bar    = quarters - ((double)bar_index * quarters_per_bar);
	if (in_bar < 0.0) {
		in_bar = 0.0;
	}

	int beat_index = (int)std::floor (in_bar / quarters_per_beat_unit);
	if (beat_index < 0) {
		beat_index = 0;
	}
	if (beat_index >= time_sig_num) {
		beat_index = time_sig_num - 1;
	}

	double in_beat = in_bar - ((double)beat_index * quarters_per_beat_unit);
	if (in_beat < 0.0) {
		in_beat = 0.0;
	}
	if (in_beat > quarters_per_beat_unit) {
		in_beat = quarters_per_beat_unit;
	}

	int tick = (int)std::llround (in_beat * (double)ticks_per_quarter);
	if (tick >= ticks_per_beat_unit) {
		tick -= ticks_per_beat_unit;
		++beat_index;
	}
	if (beat_index >= time_sig_num) {
		beat_index = 0;
		++bar_index;
	}

	bar_out  = bar_index + 1;
	beat_out = beat_index + 1;
	tick_out = std::max (0, tick);
	return true;
}

static bool
parse_midi_json_channel_base (
    const pt::ptree& midi_root,
    bool&            one_based,
    bool&            explicit_base,
    std::string&     error)
{
	error.clear ();
	one_based     = true;
	explicit_base = false;

	const std::optional<std::string> base_opt = get_optional_std<std::string> (midi_root, "channel_base");
	if (!base_opt) {
		return true;
	}

	explicit_base    = true;
	std::string base = *base_opt;
	std::transform (base.begin (), base.end (), base.begin (), ::tolower);
	if (base == "one" || base == "1") {
		one_based = true;
		return true;
	}
	if (base == "zero" || base == "0") {
		one_based = false;
		return true;
	}

	error = "Invalid midi.channel_base (expected \"one\" or \"zero\")";
	return false;
}

static bool
parse_midi_json_channel_value (
    int64_t      in,
    bool         one_based,
    const char*  field_name,
    int&         raw_channel,
    std::string& error)
{
	if (one_based) {
		if (in < 1 || in > 16) {
			std::ostringstream ss;
			ss << "Invalid " << field_name << " (expected 1..16 for channel_base=\"one\")";
			error = ss.str ();
			return false;
		}
		raw_channel = (int)in - 1;
		return true;
	}

	if (in < 0 || in > 15) {
		std::ostringstream ss;
		ss << "Invalid " << field_name << " (expected 0..15 for channel_base=\"zero\")";
		error = ss.str ();
		return false;
	}
	raw_channel = (int)in;
	return true;
}

static bool
parse_midi_json_events (
    const pt::ptree&               midi_root,
    std::vector<MidiJsonEventDef>& expanded_events,
    int&                           channel,
    bool&                          one_based_channel_input,
    bool&                          is_drum_mode,
    int&                           ticks_per_quarter,
    int&                           time_sig_num,
    int&                           time_sig_den,
    std::vector<std::string>&      warnings,
    std::string&                   error)
{
	expanded_events.clear ();
	warnings.clear ();
	error.clear ();

	bool explicit_channel_base = false;
	if (!parse_midi_json_channel_base (midi_root, one_based_channel_input, explicit_channel_base, error)) {
		return false;
	}

	is_drum_mode = midi_root.get<bool> ("is_drum_mode", false);

	const int64_t default_channel = is_drum_mode ? (one_based_channel_input ? 10 : 9) : (one_based_channel_input ? 1 : 0);
	const int64_t channel_in      = midi_root.get<int64_t> ("channel", default_channel);
	if (!parse_midi_json_channel_value (channel_in, one_based_channel_input, "midi.channel", channel, error)) {
		if (!explicit_channel_base) {
			error += "; set midi.channel_base to \"zero\" for legacy 0..15 payloads";
		}
		return false;
	}

	const int64_t tpq_in = midi_root.get<int64_t> ("ticks_per_quarter", 480);
	if (tpq_in <= 0 || tpq_in > 96000) {
		error = "Invalid midi.ticks_per_quarter (expected 1..96000)";
		return false;
	}
	ticks_per_quarter = (int)tpq_in;

	const std::string time_signature = midi_root.get<std::string> ("time_signature", "4/4");
	if (!parse_time_signature (time_signature, time_sig_num, time_sig_den)) {
		error = "Invalid midi.time_signature (expected format N/D)";
		return false;
	}

	const boost::optional<const pt::ptree&> midi_events = midi_root.get_child_optional ("midi_events");
	if (!midi_events) {
		error = "Missing midi.midi_events (expected an array of event objects)";
		return false;
	}

	std::map<int, std::vector<MidiJsonEventDef>> events_by_bar;
	for (pt::ptree::const_iterator it = midi_events->begin (); it != midi_events->end (); ++it) {
		const pt::ptree& ev = it->second;

		if (get_optional_std<std::string> (ev, "comment")) {
			error = "midi event comments are not supported";
			return false;
		}
		if (get_optional_std<std::string> (ev, "type")) {
			error = "midi event type is not supported; use l for note length instead of note_on/note_off events";
			return false;
		}

		const std::optional<int64_t> bar_opt = get_optional_std<int64_t> (ev, "bar");
		if (!bar_opt || *bar_opt < 1 || *bar_opt > 1000000) {
			error = "Each midi event must provide bar >= 1";
			return false;
		}
		const int bar = (int)*bar_opt;

		const std::optional<int64_t> repeat_opt = get_optional_std<int64_t> (ev, "repeat");
		if (repeat_opt) {
			if (get_optional_std<double> (ev, "b") || get_optional_std<int64_t> (ev, "n") || get_optional_std<int64_t> (ev, "v") || get_optional_std<double> (ev, "l") || get_optional_std<int64_t> (ev, "t") || get_optional_std<int64_t> (ev, "channel")) {
				error = "Repeat midi events must only provide bar and repeat";
				return false;
			}
			if (*repeat_opt < 1 || *repeat_opt > 1000000) {
				error = "Invalid repeat value (expected source bar >= 1)";
				return false;
			}

			const int                                                    source_bar = (int)*repeat_opt;
			std::map<int, std::vector<MidiJsonEventDef>>::const_iterator src        = events_by_bar.find (source_bar);
			if (src == events_by_bar.end ()) {
				std::ostringstream w;
				w << "Repeat skipped at bar " << bar << ": source bar " << source_bar << " not found";
				warnings.push_back (w.str ());
				continue;
			}

			for (size_t i = 0; i < src->second.size (); ++i) {
				MidiJsonEventDef copy = src->second[i];
				copy.bar              = bar;
				expanded_events.push_back (copy);
				events_by_bar[bar].push_back (copy);
			}
			continue;
		}

		const std::optional<double> beat_opt = get_optional_std<double> (ev, "b");
		if (!beat_opt || !std::isfinite (*beat_opt) || *beat_opt < 1.0) {
			error = "Each midi note event must provide b >= 1";
			return false;
		}

		const std::optional<int64_t> note_opt = get_optional_std<int64_t> (ev, "n");
		if (!note_opt || *note_opt < 0 || *note_opt > 127) {
			error = "Each midi note event must provide n (0..127)";
			return false;
		}

		const double default_length = is_drum_mode ? 0.0 : 1.0;
		const double length_in      = ev.get<double> ("l", default_length);
		if (!std::isfinite (length_in) || length_in < 0.0) {
			error = "Invalid midi event l (expected note length >= 0)";
			return false;
		}
		if (!is_drum_mode && length_in <= 0.0) {
			error = "Invalid midi event l (expected note length > 0 when is_drum_mode is false)";
			return false;
		}

		const int64_t tick_in = ev.get<int64_t> ("t", 0);
		if (tick_in < 0) {
			error = "Invalid midi event t (expected >= 0)";
			return false;
		}

		const int64_t velocity_in = ev.get<int64_t> ("v", 64);
		if (velocity_in < 0 || velocity_in > 127) {
			error = "Invalid midi event v (expected 0..127)";
			return false;
		}

		const std::optional<int64_t> event_channel_opt = get_optional_std<int64_t> (ev, "channel");
		int                          event_channel     = channel;
		if (event_channel_opt) {
			if (!parse_midi_json_channel_value (*event_channel_opt, one_based_channel_input, "midi event channel", event_channel, error)) {
				if (!explicit_channel_base) {
					error += "; set midi.channel_base to \"zero\" for legacy 0..15 payloads";
				}
				return false;
			}
		}

		MidiJsonEventDef out;
		out.bar      = bar;
		out.beat     = *beat_opt;
		out.tick     = (int)tick_in;
		out.note     = (int)*note_opt;
		out.velocity = (int)velocity_in;
		out.channel  = event_channel;
		out.length   = length_in;

		expanded_events.push_back (out);
		events_by_bar[bar].push_back (out);
	}

	return true;
}

static bool
build_midi_json_note_defs (
	const std::vector<MidiJsonEventDef>& expanded_events,
	int                                  ticks_per_quarter,
	int                                  time_sig_num,
	int                                  time_sig_den,
	std::vector<MidiJsonNoteDef>&        notes,
	std::vector<std::string>&            warnings,
	std::string&                         error)
{
	notes.clear ();
	error.clear ();

	struct TimedEvent {
		double           quarters;
		size_t           ordinal;
		MidiJsonEventDef ev;
	};

	std::vector<TimedEvent> events;
	events.reserve (expanded_events.size ());
	for (size_t i = 0; i < expanded_events.size (); ++i) {
		const double q = midi_json_event_quarters (expanded_events[i], time_sig_num, time_sig_den, ticks_per_quarter);
		if (!std::isfinite (q) || q < 0.0) {
			error = "Invalid event timing produced by midi_events";
			return false;
		}

		TimedEvent te;
		te.quarters = q;
		te.ordinal  = i;
		te.ev       = expanded_events[i];
		events.push_back (te);
	}

	std::sort (
	    events.begin (),
	    events.end (),
	    [] (const TimedEvent& a, const TimedEvent& b) {
		    if (a.quarters != b.quarters) {
			    return a.quarters < b.quarters;
		    }
		    return a.ordinal < b.ordinal;
	    });

	for (size_t i = 0; i < events.size (); ++i) {
		const MidiJsonEventDef& ev = events[i].ev;
		if (!std::isfinite (ev.length) || ev.length < 0.0) {
			std::ostringstream w;
			w << "Invalid note length skipped for note " << ev.note << " at bar " << ev.bar;
			warnings.push_back (w.str ());
			continue;
		}

		MidiJsonNoteDef n;
		n.start_quarters  = events[i].quarters;
		n.length_quarters = ev.length;
		n.note            = ev.note;
		n.velocity        = ev.velocity;
		n.channel         = ev.channel;
		notes.push_back (n);
	}

	return true;
}

static bool
create_midi_region_on_track (
    ARDOUR::Session&                      session,
    const std::shared_ptr<ARDOUR::Track>& track,
    samplepos_t                           start_sample,
    samplepos_t                           end_sample,
    const std::string&                    requested_name,
    std::shared_ptr<ARDOUR::Region>&      out_region,
    std::string&                          error)
{
	error.clear ();
	out_region.reset ();

	const std::shared_ptr<ARDOUR::MidiTrack> midi_track = std::dynamic_pointer_cast<ARDOUR::MidiTrack> (track);
	if (!midi_track) {
		error = "trackId is not a MIDI track";
		return false;
	}

	const std::shared_ptr<ARDOUR::Playlist> playlist = midi_track->playlist ();
	if (!playlist) {
		error = "Track has no playlist";
		return false;
	}

	const Temporal::timepos_t start_pos (start_sample);
	const Temporal::timepos_t end_pos (end_sample);
	const Temporal::timecnt_t region_length = start_pos.distance (end_pos);
	if (region_length.samples () <= 0) {
		error = "Invalid region length";
		return false;
	}

	std::shared_ptr<ARDOUR::MidiSource> midi_src;
	try {
		midi_src = session.create_midi_source_by_stealing_name (track);
	} catch (...) {
		midi_src.reset ();
	}
	if (!midi_src) {
		error = "Failed to create MIDI source";
		return false;
	}

	midi_track->mpe_prepare_source (midi_src); /* Hypnomix MPE: Discrete bend, pressure, CC 74 on an MPE track */

	ARDOUR::SourceList srcs;
	srcs.push_back (std::dynamic_pointer_cast<ARDOUR::Source> (midi_src));
	if (srcs.empty () || !srcs.front ()) {
		error = "Failed to resolve MIDI source";
		return false;
	}

	const Temporal::timecnt_t source_start (Temporal::BeatTime); /* zero beats */

	PBD::PropertyList whole_file_props;
	whole_file_props.add (ARDOUR::Properties::start, source_start);
	whole_file_props.add (ARDOUR::Properties::length, region_length);
	whole_file_props.add (ARDOUR::Properties::automatic, true);
	whole_file_props.add (ARDOUR::Properties::whole_file, true);
	whole_file_props.add (ARDOUR::Properties::name, PBD::basename_nosuffix (midi_src->name ()));
	whole_file_props.add (ARDOUR::Properties::opaque, session.config.get_draw_opaque_midi_regions ());

	std::shared_ptr<ARDOUR::Region> whole_file_region = ARDOUR::RegionFactory::create (srcs, whole_file_props);
	if (!whole_file_region) {
		error = "Failed to create whole-file MIDI region";
		return false;
	}

	PBD::PropertyList playlist_region_props;
	if (requested_name.empty ()) {
		playlist_region_props.add (ARDOUR::Properties::name, whole_file_region->name ());
	} else {
		playlist_region_props.add (ARDOUR::Properties::name, requested_name);
	}

	std::shared_ptr<ARDOUR::Region> region = ARDOUR::RegionFactory::create (whole_file_region, playlist_region_props);
	if (!region) {
		error = "Failed to create MIDI playlist region";
		return false;
	}

	session.begin_reversible_command ("add midi region");
	playlist->clear_changes ();
	playlist->clear_owned_changes ();
	region->set_position (start_pos);
	playlist->add_region (region, start_pos, 1.0, false);
	playlist->rdiff_and_add_command (&session);
	session.commit_reversible_command ();

	out_region = region;
	return true;
}

static std::string
midi_region_brief_json (const std::shared_ptr<ARDOUR::Region>& region)
{
	const samplepos_t start_sample = region->position_sample ();
	const samplepos_t end_sample   = start_sample + region->length_samples ();

	std::ostringstream ss;
	ss << "{\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
	   << ",\"name\":\"" << json_escape (region->name ()) << "\""
	   << ",\"type\":\"midi\"";

	const std::shared_ptr<ARDOUR::Playlist> playlist = region->playlist ();
	if (playlist) {
		ss << ",\"playlistId\":\"" << json_escape (playlist->id ().to_s ()) << "\"";
	} else {
		ss << ",\"playlistId\":null";
	}

	ss << ",\"startSample\":" << start_sample
	   << ",\"endSample\":" << end_sample
	   << ",\"lengthSamples\":" << region->length_samples ()
	   << ",\"startBbt\":" << bbt_json_at_sample (start_sample)
	   << ",\"endBbt\":" << bbt_json_at_sample (end_sample)
	   << "}";
	return ss.str ();
}

static std::string
midi_note_json (
    const std::shared_ptr<ARDOUR::Region>&                region,
    const std::shared_ptr<Evoral::Note<Temporal::Beats>>& note,
    const std::string&                                    position_origin)
{
	const Temporal::Beats start_source_beats        = note->time ();
	const Temporal::Beats length_beats              = note->length ();
	const Temporal::Beats end_source_beats          = start_source_beats + length_beats;
	const Temporal::Beats start_region_beats        = region->source_beats_to_region_time (start_source_beats).beats ();
	const Temporal::Beats end_region_beats          = region->source_beats_to_region_time (end_source_beats).beats ();
	const double          start_source_beats_double = start_source_beats.get_beats () + (start_source_beats.get_ticks () / (double)Temporal::ticks_per_beat);
	const double          start_region_beats_double = start_region_beats.get_beats () + (start_region_beats.get_ticks () / (double)Temporal::ticks_per_beat);
	const double          length_beats_double       = length_beats.get_beats () + (length_beats.get_ticks () / (double)Temporal::ticks_per_beat);
	const double          end_source_beats_double   = end_source_beats.get_beats () + (end_source_beats.get_ticks () / (double)Temporal::ticks_per_beat);
	const double          end_region_beats_double   = end_region_beats.get_beats () + (end_region_beats.get_ticks () / (double)Temporal::ticks_per_beat);

	const samplepos_t start_sample = region->source_beats_to_absolute_time (start_source_beats).samples ();
	const samplepos_t end_sample   = region->source_beats_to_absolute_time (end_source_beats).samples ();

	std::ostringstream ss;
	ss << "{\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
	   << ",\"regionName\":\"" << json_escape (region->name ()) << "\""
	   << ",\"noteId\":" << note->id ()
	   << ",\"note\":" << (int)note->note ()
	   << ",\"velocity\":" << (int)note->velocity ()
	   << ",\"channel\":" << ((int)note->channel () + 1)
	   << ",\"channelRaw\":" << (int)note->channel ()
	   << ",\"startRegionBeats\":" << start_region_beats_double
	   << ",\"startSourceBeats\":" << start_source_beats_double
	   << ",\"lengthBeats\":" << length_beats_double
	   << ",\"endRegionBeats\":" << end_region_beats_double
	   << ",\"endSourceBeats\":" << end_source_beats_double
	   << ",\"startSample\":" << start_sample
	   << ",\"endSample\":" << end_sample
	   << ",\"startBbt\":" << bbt_json_at_sample (start_sample)
	   << ",\"endBbt\":" << bbt_json_at_sample (end_sample)
	   << ",\"positionOrigin\":\"" << json_escape (position_origin) << "\""
	   << "}";

	return ss.str ();
}

static bool
valid_fader_position (double p)
{
	return std::isfinite (p) && p >= 0.0 && p <= 1.0;
}

static bool
valid_fader_db (double d)
{
	if (std::isnan (d)) {
		return false;
	}

	if (std::isinf (d)) {
		return d < 0.0;
	}

	/* Match OSC silence floor and enforce explicit MCP dB bounds. */
	return d >= -193.0 && d <= 6.0;
}

static bool
db_is_silence_floor (double db)
{
	return !std::isfinite (db) || db <= -192.0;
}

static double
db_to_gain_with_floor (double db)
{
	return db_is_silence_floor (db) ? 0.0 : dB_to_coefficient (db);
}

static double
normalized_db_value (double db)
{
	if (db_is_silence_floor (db)) {
		return -193.0;
	}

	/* Avoid scientific-notation near-zero noise in JSON output. */
	return (std::fabs (db) < 1e-6) ? 0.0 : db;
}

/* Hypnomix control truth: automation state helpers for mixer reads. */
static const char*
hx_control_auto_state_str (const std::shared_ptr<ARDOUR::AutomationControl>& ctl)
{
	if (!ctl) {
		return "manual";
	}
	switch (ctl->automation_state ()) {
		case ARDOUR::Play:
			return "play";
		case ARDOUR::Write:
			return "write";
		case ARDOUR::Touch:
			return "touch";
		case ARDOUR::Latch:
			return "latch";
		default:
			return "manual";
	}
}

static bool
hx_control_has_events (const std::shared_ptr<ARDOUR::AutomationControl>& ctl)
{
	if (!ctl) {
		return false;
	}
	std::shared_ptr<const ARDOUR::AutomationList> al = ctl->alist ();
	return al && !al->empty ();
}

static std::string
hx_control_automation_json (const std::shared_ptr<ARDOUR::AutomationControl>& ctl)
{
	std::ostringstream ss;
	ss << "{\"automation\":\"" << hx_control_auto_state_str (ctl) << "\""
	   << ",\"has_events\":" << (hx_control_has_events (ctl) ? "true" : "false")
	   << "}";
	return ss.str ();
}

static std::string
track_fader_json (const std::shared_ptr<ARDOUR::Route>& route)
{
	std::shared_ptr<ARDOUR::AutomationControl> gain     = route ? route->gain_control () : std::shared_ptr<ARDOUR::AutomationControl> ();
	const double                               position = gain ? gain->internal_to_interface (gain->get_value ()) : 0.0;
	double                                     db       = -193.0;

	if (gain && gain->get_value () > 0.0) {
		db = accurate_coefficient_to_dB (gain->get_value ());
		if (!std::isfinite (db)) {
			db = -193.0;
		}
	}

	std::ostringstream ss;
	ss << "{\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
	   << ",\"name\":\"" << json_escape (route->name ()) << "\""
	   << ",\"position\":" << position
	   << ",\"db\":" << normalized_db_value (db)
	   << ",\"automation\":\"" << hx_control_auto_state_str (gain) << "\""
	   << ",\"has_events\":" << (hx_control_has_events (gain) ? "true" : "false")
	   << "}";
	return ss.str ();
}

static std::string
send_list_json (const std::shared_ptr<ARDOUR::Route>& route)
{
	std::ostringstream ss;
	ss << "[";

	bool first = true;
	for (uint32_t i = 0;; ++i) {
		std::shared_ptr<ARDOUR::Processor> p = route->nth_send (i);
		if (!p) {
			break;
		}

		std::shared_ptr<ARDOUR::AutomationControl> gain     = route->send_level_controllable (i);
		const double                               position = gain ? gain->internal_to_interface (gain->get_value ()) : 0.0;
		double                                     db       = -193.0;
		if (gain && gain->get_value () > 0.0) {
			db = accurate_coefficient_to_dB (gain->get_value ());
			if (!std::isfinite (db)) {
				db = -193.0;
			}
		}

		if (!first) {
			ss << ",";
		}
		first = false;

		ss << "{\"index\":" << i
		   << ",\"name\":\"" << json_escape (route->send_name (i)) << "\""
		   << ",\"active\":" << (p->active () ? "true" : "false")
		   << ",\"preFader\":" << (p->get_pre_fader () ? "true" : "false")
		   << ",\"postFader\":" << (p->get_pre_fader () ? "false" : "true")
		   << ",\"position\":" << position
		   << ",\"db\":" << normalized_db_value (db)
		   << ",\"automation\":\"" << hx_control_auto_state_str (gain) << "\""
		   << ",\"has_events\":" << (hx_control_has_events (gain) ? "true" : "false");

		std::shared_ptr<ARDOUR::InternalSend> isend = std::dynamic_pointer_cast<ARDOUR::InternalSend> (p);
		if (isend) {
			std::shared_ptr<ARDOUR::Route> target = isend->target_route ();
			if (target) {
				ss << ",\"targetRouteId\":\"" << json_escape (target->id ().to_s ()) << "\""
				   << ",\"targetRouteName\":\"" << json_escape (target->name ()) << "\"";
			}
		}

		ss << "}";
	}

	ss << "]";
	return ss.str ();
}

static std::string
send_level_json (const std::shared_ptr<ARDOUR::Route>& route, uint32_t send_index)
{
	std::shared_ptr<ARDOUR::Processor>         p        = route ? route->nth_send (send_index) : std::shared_ptr<ARDOUR::Processor> ();
	std::shared_ptr<ARDOUR::AutomationControl> gain     = route ? route->send_level_controllable (send_index) : std::shared_ptr<ARDOUR::AutomationControl> ();
	const double                               position = gain ? gain->internal_to_interface (gain->get_value ()) : 0.0;
	double                                     db       = -193.0;

	if (gain && gain->get_value () > 0.0) {
		db = accurate_coefficient_to_dB (gain->get_value ());
		if (!std::isfinite (db)) {
			db = -193.0;
		}
	}

	std::ostringstream ss;
	ss << "{\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
	   << ",\"routeName\":\"" << json_escape (route->name ()) << "\""
	   << ",\"sendIndex\":" << send_index
	   << ",\"name\":\"" << json_escape (route->send_name (send_index)) << "\""
	   << ",\"active\":" << ((p && p->active ()) ? "true" : "false")
	   << ",\"preFader\":" << ((p && p->get_pre_fader ()) ? "true" : "false")
	   << ",\"postFader\":" << ((p && p->get_pre_fader ()) ? "false" : "true")
	   << ",\"position\":" << position
	   << ",\"db\":" << normalized_db_value (db)
	   << ",\"automation\":\"" << hx_control_auto_state_str (gain) << "\""
	   << ",\"has_events\":" << (hx_control_has_events (gain) ? "true" : "false");

	std::shared_ptr<ARDOUR::InternalSend> isend = std::dynamic_pointer_cast<ARDOUR::InternalSend> (p);
	if (isend) {
		std::shared_ptr<ARDOUR::Route> target = isend->target_route ();
		if (target) {
			ss << ",\"targetRouteId\":\"" << json_escape (target->id ().to_s ()) << "\""
			   << ",\"targetRouteName\":\"" << json_escape (target->name ()) << "\"";
		}
	}

	ss << "}";
	return ss.str ();
}

static bool
find_internal_send_index (
    const std::shared_ptr<ARDOUR::Route>& source_route,
    const std::shared_ptr<ARDOUR::Route>& target_route,
    uint32_t&                             send_index_out)
{
	if (!source_route || !target_route) {
		return false;
	}

	for (uint32_t i = 0;; ++i) {
		std::shared_ptr<ARDOUR::Processor> p = source_route->nth_send (i);
		if (!p) {
			break;
		}

		std::shared_ptr<ARDOUR::InternalSend> isend = std::dynamic_pointer_cast<ARDOUR::InternalSend> (p);
		if (!isend) {
			continue;
		}

		std::shared_ptr<ARDOUR::Route> target = isend->target_route ();
		if (target && target->id () == target_route->id ()) {
			send_index_out = i;
			return true;
		}
	}

	return false;
}

static bool
recreate_aux_send_with_position (
    const std::shared_ptr<ARDOUR::Route>& source_route,
    uint32_t                              send_index,
    bool                                  post_fader,
    uint32_t&                             resolved_send_index,
    std::string&                          error)
{
	if (!source_route) {
		error = "Route not found";
		return false;
	}

	std::shared_ptr<ARDOUR::Processor> send_proc = source_route->nth_send (send_index);
	if (!send_proc) {
		error = "Send not found";
		return false;
	}

	std::shared_ptr<ARDOUR::InternalSend> isend = std::dynamic_pointer_cast<ARDOUR::InternalSend> (send_proc);
	if (!isend) {
		error = "Only internal aux sends are supported";
		return false;
	}

	std::shared_ptr<ARDOUR::Route> target_route = isend->target_route ();
	if (!target_route) {
		error = "Send target route not found";
		return false;
	}

	if (((!send_proc->get_pre_fader ()) && post_fader) || (send_proc->get_pre_fader () && !post_fader)) {
		resolved_send_index = send_index;
		return true;
	}

	std::shared_ptr<ARDOUR::AutomationControl> send_gain       = source_route->send_level_controllable (send_index);
	std::shared_ptr<ARDOUR::AutomationControl> send_enable     = source_route->send_enable_controllable (send_index);
	std::shared_ptr<ARDOUR::AutomationControl> send_pan        = source_route->send_pan_azimuth_controllable (send_index);
	std::shared_ptr<ARDOUR::AutomationControl> send_pan_enable = source_route->send_pan_azimuth_enable_controllable (send_index);

	const bool   have_gain         = !!send_gain;
	const bool   have_enable       = !!send_enable;
	const bool   have_pan          = !!send_pan;
	const bool   have_pan_enable   = !!send_pan_enable;
	const bool   processor_enabled = send_proc->enabled ();
	const double gain_value        = have_gain ? send_gain->get_value () : 0.0;
	const double enable_value      = have_enable ? send_enable->get_value () : 0.0;
	const double pan_value         = have_pan ? send_pan->get_value () : 0.0;
	const double pan_enable_value  = have_pan_enable ? send_pan_enable->get_value () : 0.0;

	if (source_route->remove_processor (send_proc) != 0) {
		error = "Failed to remove existing send";
		return false;
	}

	std::shared_ptr<ARDOUR::Processor> before = source_route->before_processor_for_placement (post_fader ? ARDOUR::PostFader : ARDOUR::PreFader);
	if (source_route->add_aux_send (target_route, before) != 0) {
		error = "Failed to re-create send at requested position";
		return false;
	}

	if (!find_internal_send_index (source_route, target_route, resolved_send_index)) {
		error = "Send not found after re-create";
		return false;
	}

	if (have_gain) {
		if (std::shared_ptr<ARDOUR::AutomationControl> c = source_route->send_level_controllable (resolved_send_index)) {
			c->set_value (gain_value, PBD::Controllable::NoGroup);
		}
	}
	if (have_enable) {
		if (std::shared_ptr<ARDOUR::AutomationControl> c = source_route->send_enable_controllable (resolved_send_index)) {
			c->set_value (enable_value, PBD::Controllable::NoGroup);
		}
	} else {
		if (std::shared_ptr<ARDOUR::Processor> p = source_route->nth_send (resolved_send_index)) {
			p->enable (processor_enabled);
		}
	}
	if (have_pan) {
		if (std::shared_ptr<ARDOUR::AutomationControl> c = source_route->send_pan_azimuth_controllable (resolved_send_index)) {
			c->set_value (pan_value, PBD::Controllable::NoGroup);
		}
	}
	if (have_pan_enable) {
		if (std::shared_ptr<ARDOUR::AutomationControl> c = source_route->send_pan_azimuth_enable_controllable (resolved_send_index)) {
			c->set_value (pan_enable_value, PBD::Controllable::NoGroup);
		}
	}

	return true;
}

static std::string
plugin_list_json (const std::shared_ptr<ARDOUR::Route>& route)
{
	std::ostringstream ss;
	ss << "[";

	bool first = true;
	for (uint32_t i = 0;; ++i) {
		std::shared_ptr<ARDOUR::Processor> p = route->nth_plugin (i);
		if (!p) {
			break;
		}
		if (!p->display_to_user ()) {
			continue;
		}

		if (!first) {
			ss << ",";
		}
		first = false;

		ss << "{\"index\":" << i
		   << ",\"name\":\"" << json_escape (p->name ()) << "\""
		   << ",\"displayName\":\"" << json_escape (p->display_name ()) << "\""
		   << ",\"preFader\":" << (p->get_pre_fader () ? "true" : "false")
		   << ",\"postFader\":" << (p->get_pre_fader () ? "false" : "true")
		   << ",\"active\":" << (p->active () ? "true" : "false")
		   << ",\"enabled\":" << (p->enabled () ? "true" : "false")
		   << ",\"parameterAutomation\":[";
		std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (p);
		if (pi && pi->plugin ()) {
			std::shared_ptr<ARDOUR::Plugin> pip = pi->plugin ();
			bool                            first_pa = true;
			for (uint32_t ppi = 0; ppi < pip->parameter_count (); ++ppi) {
				bool           ok  = false;
				const uint32_t cid = pip->nth_parameter (ppi, ok);
				if (!ok || !pip->parameter_is_input (cid) || !pip->parameter_is_control (cid)) {
					continue;
				}
				const Evoral::Parameter                    param (ARDOUR::PluginAutomation, 0, cid);
				std::shared_ptr<ARDOUR::AutomationControl> ac = pi->automation_control (param);
				if (!ac || (ac->flags () & PBD::Controllable::NotAutomatable) || !ac->alist ()) {
					continue;
				}
				if (ac->automation_state () == ARDOUR::Off && ac->alist ()->empty ()) {
					continue;
				}
				const std::string label = pip->describe_parameter (param);
				if (label == "hidden") {
					continue;
				}
				if (!first_pa) {
					ss << ",";
				}
				first_pa = false;
				ss << "{\"parameterIndex\":" << ppi
				   << ",\"controlId\":" << cid
				   << ",\"label\":\"" << json_escape (label) << "\""
				   << ",\"automation\":\"" << hx_control_auto_state_str (ac) << "\""
				   << ",\"has_events\":" << (hx_control_has_events (ac) ? "true" : "false")
				   << "}";
			}
		}
		ss << "]}";
	}

	ss << "]";
	return ss.str ();
}

static int
plugin_index_for_processor (
    const std::shared_ptr<ARDOUR::Route>&     route,
    const std::shared_ptr<ARDOUR::Processor>& processor)
{
	if (!route || !processor) {
		return -1;
	}

	for (uint32_t i = 0;; ++i) {
		std::shared_ptr<ARDOUR::Processor> p = route->nth_plugin (i);
		if (!p) {
			break;
		}
		if (p == processor) {
			return (int)i;
		}
	}

	return -1;
}

static bool
wait_for_plugin_index (
    const std::shared_ptr<ARDOUR::Route>&     route,
    const std::shared_ptr<ARDOUR::Processor>& processor,
    int                                       target_index,
    int                                       timeout_ms,
    int&                                      resolved_index)
{
	const std::chrono::steady_clock::time_point deadline =
	    std::chrono::steady_clock::now () + std::chrono::milliseconds (timeout_ms);

	for (;;) {
		resolved_index = plugin_index_for_processor (route, processor);
		if (resolved_index == target_index) {
			return true;
		}
		if (std::chrono::steady_clock::now () >= deadline) {
			return false;
		}
		std::this_thread::sleep_for (std::chrono::milliseconds (2));
	}
}

static bool
wait_for_plugin_post_fader (
    const std::shared_ptr<ARDOUR::Route>&     route,
    const std::shared_ptr<ARDOUR::Processor>& processor,
    bool                                      target_post_fader,
    int                                       timeout_ms,
    int&                                      resolved_index,
    bool&                                     resolved_post_fader)
{
	const std::chrono::steady_clock::time_point deadline =
	    std::chrono::steady_clock::now () + std::chrono::milliseconds (timeout_ms);

	for (;;) {
		resolved_index      = plugin_index_for_processor (route, processor);
		resolved_post_fader = !processor->get_pre_fader ();
		if (resolved_index >= 0 && resolved_post_fader == target_post_fader) {
			return true;
		}
		if (std::chrono::steady_clock::now () >= deadline) {
			return false;
		}
		std::this_thread::sleep_for (std::chrono::milliseconds (2));
	}
}

static std::string
lower_ascii (std::string s)
{
	std::transform (
	    s.begin (),
	    s.end (),
	    s.begin (),
	    [] (unsigned char c) -> unsigned char { return (unsigned char)std::tolower (c); });
	return s;
}

static std::string
plugin_type_token (ARDOUR::PluginType type)
{
	switch (type) {
		case ARDOUR::AudioUnit:
			return "audiounit";
		case ARDOUR::LADSPA:
			return "ladspa";
		case ARDOUR::LV2:
			return "lv2";
		case ARDOUR::Windows_VST:
			return "windows_vst";
		case ARDOUR::LXVST:
			return "lxvst";
		case ARDOUR::MacVST:
			return "macvst";
		case ARDOUR::Lua:
			return "lua";
		case ARDOUR::VST3:
			return "vst3";
		default:
			return "unknown";
	}
}

static bool
parse_plugin_type_token (const std::string& value, ARDOUR::PluginType& type)
{
	const std::string token = lower_ascii (value);
	if (token == "audiounit" || token == "audio-unit" || token == "audio_unit" || token == "au") {
		type = ARDOUR::AudioUnit;
		return true;
	}
	if (token == "ladspa") {
		type = ARDOUR::LADSPA;
		return true;
	}
	if (token == "lv2") {
		type = ARDOUR::LV2;
		return true;
	}
	if (token == "windows_vst" || token == "windows_vst2" || token == "winvst" || token == "vst2_windows") {
		type = ARDOUR::Windows_VST;
		return true;
	}
	if (token == "lxvst" || token == "linux_vst" || token == "linux_vst2" || token == "vst2_linux") {
		type = ARDOUR::LXVST;
		return true;
	}
	if (token == "macvst" || token == "mac_vst" || token == "mac_vst2" || token == "vst2_mac") {
		type = ARDOUR::MacVST;
		return true;
	}
	if (token == "lua") {
		type = ARDOUR::Lua;
		return true;
	}
	if (token == "vst3") {
		type = ARDOUR::VST3;
		return true;
	}
	return false;
}

static std::string
plugin_status_string (ARDOUR::PluginManager::PluginStatusType status)
{
	switch (status) {
		case ARDOUR::PluginManager::Normal:
			return "normal";
		case ARDOUR::PluginManager::Favorite:
			return "favorite";
		case ARDOUR::PluginManager::Hidden:
			return "hidden";
		case ARDOUR::PluginManager::Concealed:
			return "concealed";
		default:
			return "unknown";
	}
}

static std::string
plugin_catalog_id (const ARDOUR::PluginInfoPtr& info)
{
	return plugin_type_token (info->type) + ":" + info->unique_id;
}

static bool
is_midi_effect_plugin (const ARDOUR::PluginInfoPtr& info)
{
	if (!info || info->is_instrument ()) {
		return false;
	}
	const std::string cat = lower_ascii (info->category);
	if (cat == "midi_effect" || cat == "midi effect" || cat == "midi") {
		return true;
	}
	if (info->n_inputs.n_midi () > 0 && info->n_outputs.n_midi () > 0) {
		return true;
	}
	if (info->type == ARDOUR::Lua) {
		const std::string p = lower_ascii (info->path);
		if (p.find ("simple_arp.lua") != std::string::npos ||
		    p.find ("barlow_arp.lua") != std::string::npos ||
		    p.find ("raptor_arp.lua") != std::string::npos ||
		    p.find ("hx_chord.lua") != std::string::npos ||
		    p.find ("hx_scale.lua") != std::string::npos) {
			return true;
		}
	}
	return false;
}

static bool
plugin_matches_search (const ARDOUR::PluginInfoPtr& info, const std::string& search_lower)
{
	if (search_lower.empty ()) {
		return true;
	}

	const std::string category = is_midi_effect_plugin (info) ? "midi_effect" : info->category;
	const std::string haystack = lower_ascii (
	    info->name + " " + info->creator + " " + category + " " + info->category + " " + info->unique_id + " " + info->path);
	return haystack.find (search_lower) != std::string::npos;
}

static void
append_plugin_catalog_entries_json (
    std::ostringstream&                      out,
    const ARDOUR::PluginInfoList&            infos,
    ARDOUR::PluginManager&                   manager,
    const std::string&                       search_lower,
    const std::optional<ARDOUR::PluginType>& type_filter,
    bool                                     include_hidden,
    bool                                     include_internal,
    bool&                                    first_entry,
    size_t&                                  count)
{
	for (ARDOUR::PluginInfoList::const_iterator i = infos.begin (); i != infos.end (); ++i) {
		const ARDOUR::PluginInfoPtr& info = *i;
		if (!info) {
			continue;
		}

		if (type_filter && info->type != *type_filter) {
			continue;
		}
		if (!include_internal && info->is_internal ()) {
			continue;
		}

		const ARDOUR::PluginManager::PluginStatusType status = manager.get_status (info);
		const bool                                    hidden = status == ARDOUR::PluginManager::Hidden || status == ARDOUR::PluginManager::Concealed;
		if (!include_hidden && hidden) {
			continue;
		}
		if (!plugin_matches_search (info, search_lower)) {
			continue;
		}

		if (!first_entry) {
			out << ",";
		}
		first_entry = false;
		++count;

		const std::string category = is_midi_effect_plugin (info) ? "midi_effect" : info->category;

		out << "{\"pluginId\":\"" << json_escape (plugin_catalog_id (info)) << "\""
		    << ",\"type\":\"" << json_escape (plugin_type_token (info->type)) << "\""
		    << ",\"typeLabel\":\"" << json_escape (ARDOUR::PluginManager::plugin_type_name (info->type, false)) << "\""
		    << ",\"name\":\"" << json_escape (info->name) << "\""
		    << ",\"category\":\"" << json_escape (category) << "\""
		    << ",\"creator\":\"" << json_escape (info->creator) << "\""
		    << ",\"uniqueId\":\"" << json_escape (info->unique_id) << "\""
		    << ",\"path\":\"" << json_escape (info->path) << "\""
		    << ",\"status\":\"" << json_escape (plugin_status_string (status)) << "\""
		    << ",\"favorite\":" << (status == ARDOUR::PluginManager::Favorite ? "true" : "false")
		    << ",\"hidden\":" << (status == ARDOUR::PluginManager::Hidden ? "true" : "false")
		    << ",\"concealed\":" << (status == ARDOUR::PluginManager::Concealed ? "true" : "false")
		    << ",\"isInternal\":" << (info->is_internal () ? "true" : "false")
		    << ",\"isEffect\":" << (info->is_effect () ? "true" : "false")
		    << ",\"isInstrument\":" << (info->is_instrument () ? "true" : "false")
		    << ",\"isUtility\":" << (info->is_utility () ? "true" : "false")
		    << ",\"isAnalyzer\":" << (info->is_analyzer () ? "true" : "false")
		    << ",\"needsMidiInput\":" << (info->needs_midi_input () ? "true" : "false")
		    << ",\"nInputs\":{\"audio\":" << info->n_inputs.n_audio () << ",\"midi\":" << info->n_inputs.n_midi () << "}"
		    << ",\"nOutputs\":{\"audio\":" << info->n_outputs.n_audio () << ",\"midi\":" << info->n_outputs.n_midi () << "}"
		    << "}";
	}
}

static void
append_all_plugin_infos (std::vector<ARDOUR::PluginInfoPtr>& infos, const ARDOUR::PluginInfoList& list)
{
	for (ARDOUR::PluginInfoList::const_iterator i = list.begin (); i != list.end (); ++i) {
		if (*i) {
			infos.push_back (*i);
		}
	}
}

static bool
resolve_plugin_info_for_add (
    ARDOUR::PluginManager& manager,
    const std::string&     plugin_id,
    const std::string&     type_token,
    const std::string&     unique_id,
    ARDOUR::PluginInfoPtr& resolved,
    std::string&           error)
{
	resolved.reset ();
	error.clear ();

	std::optional<ARDOUR::PluginType> requested_type;
	std::string                       requested_unique_id;

	if (!plugin_id.empty ()) {
		const std::string::size_type sep = plugin_id.find (':');
		if (sep == std::string::npos || sep == 0 || sep + 1 >= plugin_id.size ()) {
			error = "Invalid pluginId (expected type:uniqueId)";
			return false;
		}

		ARDOUR::PluginType parsed_type;
		if (!parse_plugin_type_token (plugin_id.substr (0, sep), parsed_type)) {
			error = "Invalid pluginId type token";
			return false;
		}
		requested_type      = parsed_type;
		requested_unique_id = plugin_id.substr (sep + 1);
	} else {
		if (!type_token.empty ()) {
			ARDOUR::PluginType parsed_type;
			if (!parse_plugin_type_token (type_token, parsed_type)) {
				error = "Invalid plugin type";
				return false;
			}
			requested_type = parsed_type;
		}

		if (!unique_id.empty ()) {
			requested_unique_id = unique_id;
		}
	}

	if (requested_unique_id.empty ()) {
		error = "Missing plugin identifier (provide pluginId or uniqueId)";
		return false;
	}

	std::vector<ARDOUR::PluginInfoPtr> all;
	append_all_plugin_infos (all, manager.windows_vst_plugin_info ());
	append_all_plugin_infos (all, manager.lxvst_plugin_info ());
	append_all_plugin_infos (all, manager.mac_vst_plugin_info ());
	append_all_plugin_infos (all, manager.vst3_plugin_info ());
	append_all_plugin_infos (all, manager.au_plugin_info ());
	append_all_plugin_infos (all, manager.ladspa_plugin_info ());
	append_all_plugin_infos (all, manager.lv2_plugin_info ());
	append_all_plugin_infos (all, manager.lua_plugin_info ());

	size_t matches = 0;
	for (size_t i = 0; i < all.size (); ++i) {
		const ARDOUR::PluginInfoPtr& info = all[i];
		if (!info || info->unique_id != requested_unique_id) {
			continue;
		}
		if (requested_type && info->type != *requested_type) {
			continue;
		}
		resolved = info;
		++matches;
	}

	if (matches == 0) {
		error = "Plugin not found";
		return false;
	}
	if (matches > 1 && !requested_type) {
		error = "Ambiguous uniqueId across plugin types; provide plugin type";
		resolved.reset ();
		return false;
	}

	return true;
}

static std::string
variant_type_string (ARDOUR::Variant::Type type)
{
	switch (type) {
		case ARDOUR::Variant::BEATS:
			return "BEATS";
		case ARDOUR::Variant::BOOL:
			return "BOOL";
		case ARDOUR::Variant::DOUBLE:
			return "DOUBLE";
		case ARDOUR::Variant::FLOAT:
			return "FLOAT";
		case ARDOUR::Variant::INT:
			return "INT";
		case ARDOUR::Variant::LONG:
			return "LONG";
		case ARDOUR::Variant::NOTHING:
			return "NOTHING";
		case ARDOUR::Variant::PATH:
			return "PATH";
		case ARDOUR::Variant::STRING:
			return "STRING";
		case ARDOUR::Variant::URI:
			return "URI";
		default:
			return "UNKNOWN";
	}
}

static std::string
plug_insert_base_descriptor_json (
    const std::shared_ptr<ARDOUR::PlugInsertBase>& pib,
    int                                            plugin_index,
    const std::string&                             name,
    const std::string&                             display_name,
    bool                                           enabled,
    bool                                           active,
    std::string*                                   error_message)
{
	if (!pib) {
		if (error_message) {
			*error_message = "Plugin instance unavailable";
		}
		return std::string ();
	}

	std::shared_ptr<ARDOUR::Plugin> pip = pib->plugin ();
	if (!pip) {
		if (error_message) {
			*error_message = "Plugin instance unavailable";
		}
		return std::string ();
	}

	std::ostringstream ss;
	ss << "{\"plugin\":{\"index\":" << plugin_index
	   << ",\"name\":\"" << json_escape (name) << "\""
	   << ",\"displayName\":\"" << json_escape (display_name) << "\""
	   << ",\"enabled\":" << (enabled ? "true" : "false")
	   << ",\"active\":" << (active ? "true" : "false")
	   << ",\"maker\":\"" << json_escape (pip->maker ()) << "\""
	   << ",\"label\":\"" << json_escape (pip->label ()) << "\""
	   << ",\"uniqueId\":\"" << json_escape (pip->unique_id ()) << "\""
	   << "},\"parameters\":[";

	bool ok    = false;
	bool first = true;
	for (uint32_t ppi = 0; ppi < pip->parameter_count (); ++ppi) {
		const uint32_t controlid = pip->nth_parameter (ppi, ok);
		if (!ok) {
			continue;
		}

		ARDOUR::ParameterDescriptor pd;
		if (pip->get_parameter_descriptor (controlid, pd) != 0) {
			continue;
		}

		if (!first) {
			ss << ",";
		}
		first = false;

		int flags = 0;
		flags |= pd.enumeration ? 1 : 0;
		flags |= pd.integer_step ? 2 : 0;
		flags |= pd.logarithmic ? 4 : 0;
		flags |= pd.sr_dependent ? 32 : 0;
		flags |= pd.toggled ? 64 : 0;
		flags |= pip->parameter_is_input (controlid) ? 0x80 : 0;
		std::string param_desc = pip->describe_parameter (Evoral::Parameter (ARDOUR::PluginAutomation, 0, controlid));
		flags |= (param_desc == "hidden") ? 0x100 : 0;

		/* Hypnomix: richer control metadata (default, unit, step, stepKind, group) */
		const double default_val = std::isfinite (pd.normal) ? (double)pd.normal : (std::isfinite (pd.lower) ? (double)pd.lower : 0.0);
		std::string  unit_str    = "none";
		if (pd.unit == ARDOUR::ParameterDescriptor::DB) {
			unit_str = "dB";
		} else if (pd.unit == ARDOUR::ParameterDescriptor::HZ) {
			unit_str = "Hz";
		} else if (pd.unit == ARDOUR::ParameterDescriptor::MIDI_NOTE) {
			unit_str = "midi_note";
		} else if (!pip->parameter_unit (controlid).empty ()) {
			unit_str = pip->parameter_unit (controlid); /* LV2 units:ms / units:pc */
		} else if (!pd.print_fmt.empty ()) {
			if (pd.print_fmt.find ("dB") != std::string::npos) {
				unit_str = "dB";
			} else if (pd.print_fmt.find ("Hz") != std::string::npos) {
				unit_str = "Hz";
			} else if (pd.print_fmt.find ("ms") != std::string::npos) {
				unit_str = "ms";
			} else if (pd.print_fmt.find ("%%") != std::string::npos ||
			           (pd.print_fmt.size () >= 2 && pd.print_fmt.back () == '%' && pd.print_fmt[pd.print_fmt.size () - 2] != '%')) {
				unit_str = "%";
			}
		}

		std::string step_kind = "continuous";
		double      step_val  = 0.0;
		if (pd.toggled) {
			step_kind = "toggle";
			step_val  = 1.0;
		} else if (pd.enumeration) {
			step_kind = "enum";
			step_val  = (pd.step > 0.f && std::isfinite (pd.step)) ? (double)pd.step : 1.0;
		} else if (pd.integer_step) {
			step_kind = "integer";
			step_val  = 1.0;
		} else {
			if (pd.smallstep > 0.f && std::isfinite (pd.smallstep)) {
				step_val = (double)pd.smallstep;
			} else if (pd.step > 0.f && std::isfinite (pd.step)) {
				step_val = (double)pd.step;
			} else if (std::isfinite (pd.upper) && std::isfinite (pd.lower) && pd.upper > pd.lower) {
				step_val = (double)(pd.upper - pd.lower) / 100.0;
			}
		}
		const std::string group_str = pip->parameter_group (controlid);

		ss << "{\"index\":" << ppi
		   << ",\"number\":" << (ppi + 1)
		   << ",\"controlId\":" << controlid
		   << ",\"label\":\"" << json_escape (pd.label) << "\""
		   << ",\"flags\":" << flags
		   << ",\"datatype\":\"" << variant_type_string (pd.datatype) << "\""
		   << ",\"lower\":" << pd.lower
		   << ",\"upper\":" << pd.upper
		   << ",\"printFmt\":\"" << json_escape (pd.print_fmt) << "\""
		   << ",\"isInput\":" << (pip->parameter_is_input (controlid) ? "true" : "false")
		   << ",\"isOutput\":" << (pip->parameter_is_output (controlid) ? "true" : "false")
		   << ",\"isControl\":" << (pip->parameter_is_control (controlid) ? "true" : "false")
		   << ",\"isHidden\":" << ((flags & 0x100) ? "true" : "false")
		   << ",\"default\":" << default_val
		   << ",\"unit\":\"" << json_escape (unit_str) << "\""
		   << ",\"step\":" << step_val
		   << ",\"stepKind\":\"" << step_kind << "\""
		   << ",\"group\":\"" << json_escape (group_str) << "\"";

		ss << ",\"scalePoints\":[";
		bool first_scale = true;
		if (pd.scale_points) {
			for (ARDOUR::ScalePoints::const_iterator i = pd.scale_points->begin (); i != pd.scale_points->end (); ++i) {
				if (!first_scale) {
					ss << ",";
				}
				first_scale = false;
				ss << "{\"value\":" << i->second
				   << ",\"label\":\"" << json_escape (i->first) << "\"}";
			}
		}
		ss << "]";

		std::shared_ptr<ARDOUR::AutomationControl> c =
		    std::dynamic_pointer_cast<ARDOUR::AutomationControl> (pib->control (Evoral::Parameter (ARDOUR::PluginAutomation, 0, controlid)));
		if (c) {
			ss << ",\"currentValue\":" << c->get_value ()
			   << ",\"currentInterface\":" << c->internal_to_interface (c->get_value ());
		} else if (pip->parameter_is_output (controlid)) {
			/* Hypnomix: output ports (meters and readings, e.g. Hypnomix Probe / Main) have no
			 * AutomationControl; report the plugin's live value (never NaN/inf, which JSON cannot carry) */
			float v = pip->get_parameter (controlid);
			if (!std::isfinite (v)) {
				v = pd.lower;
			}
			ss << ",\"currentValue\":" << v
			   << ",\"currentInterface\":" << (pd.upper > pd.lower ? (v - pd.lower) / (pd.upper - pd.lower) : 0.f);
		} else {
			ss << ",\"currentValue\":0"
			   << ",\"currentInterface\":0";
		}

		ss << "}";
	}

	ss << "]}";
	return ss.str ();
}

static std::string
plugin_descriptor_json (const std::shared_ptr<ARDOUR::Route>& route, int plugin_index, std::string* error_message)
{
	std::shared_ptr<ARDOUR::Processor> proc = route->nth_plugin (plugin_index);
	if (!proc) {
		if (error_message) {
			*error_message = "Plugin not found";
		}
		return std::string ();
	}

	std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
	if (!pi) {
		if (error_message) {
			*error_message = "Processor is not a plugin";
		}
		return std::string ();
	}

	return plug_insert_base_descriptor_json (pi, plugin_index, proc->name (), proc->display_name (), proc->enabled (), proc->active (), error_message);
}

static std::string
track_info_json (const std::shared_ptr<ARDOUR::Route>& route)
{
	const bool        hidden = route->is_hidden ();
	const std::string type   = route_type_string (route);

	std::shared_ptr<ARDOUR::AutomationControl> gain       = route->gain_control ();
	std::shared_ptr<ARDOUR::AutomationControl> pan        = route->pan_azimuth_control ();
	std::shared_ptr<ARDOUR::AutomationControl> mute       = route->mute_control ();
	std::shared_ptr<ARDOUR::AutomationControl> solo       = route->solo_control ();
	std::shared_ptr<ARDOUR::Track>             track      = std::dynamic_pointer_cast<ARDOUR::Track> (route);
	std::shared_ptr<ARDOUR::AutomationControl> rec_enable = track ? track->rec_enable_control () : std::shared_ptr<ARDOUR::AutomationControl> ();
	std::shared_ptr<ARDOUR::AutomationControl> rec_safe   = track ? track->rec_safe_control () : std::shared_ptr<ARDOUR::AutomationControl> ();

	std::ostringstream ss;
	ss << "{\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
	   << ",\"name\":\"" << json_escape (route->name ()) << "\""
	   << ",\"type\":\"" << type << "\""
	   << ",\"trackNumber\":" << route->track_number ()
	   << ",\"presentationOrder\":" << route->presentation_info ().order ()
	   << ",\"hidden\":" << (hidden ? "true" : "false");

	if (gain) {
		double db = -193.0;
		if (gain->get_value () > 0.0) {
			db = accurate_coefficient_to_dB (gain->get_value ());
			if (!std::isfinite (db)) {
				db = -193.0;
			}
		}

		ss << ",\"fader\":{\"position\":" << gain->internal_to_interface (gain->get_value ())
		   << ",\"db\":" << normalized_db_value (db)
		   << ",\"automation\":\"" << hx_control_auto_state_str (gain) << "\""
		   << ",\"has_events\":" << (hx_control_has_events (gain) ? "true" : "false") << "}";
	} else {
		ss << ",\"fader\":null";
	}

	if (pan) {
		ss << ",\"pan\":{\"position\":" << pan->internal_to_interface (pan->get_value ())
		   << ",\"convention\":\"0.0=right, 0.5=center, 1.0=left\""
		   << ",\"automation\":\"" << hx_control_auto_state_str (pan) << "\""
		   << ",\"has_events\":" << (hx_control_has_events (pan) ? "true" : "false") << "}";
	} else {
		ss << ",\"pan\":null";
	}

	ss << ",\"mute\":";
	if (mute) {
		ss << (mute->get_value () > 0.5 ? "true" : "false");
	} else {
		ss << "null";
	}

	ss << ",\"solo\":";
	if (solo) {
		ss << (solo->get_value () > 0.5 ? "true" : "false");
	} else {
		ss << "null";
	}

	std::shared_ptr<ARDOUR::SoloIsolateControl> solo_isolate = route->solo_isolate_control ();
	ss << ",\"soloIsolate\":";
	if (solo_isolate) {
		ss << (solo_isolate->solo_isolated () ? "true" : "false");
	} else {
		ss << "null";
	}

	std::shared_ptr<ARDOUR::SoloSafeControl> solo_safe = route->solo_safe_control ();
	ss << ",\"soloSafe\":";
	if (solo_safe) {
		ss << (solo_safe->solo_safe () ? "true" : "false");
	} else {
		ss << "null";
	}

	ss << ",\"listen\":";
	if (route->is_master () || route->is_monitor ()) {
		ss << "null";
	} else {
		std::shared_ptr<ARDOUR::InternalSend> ms = route->monitor_send ();
		ss << ((ms && ms->active ()) ? "true" : "false");
	}

	ss << ",\"monitoring\":";
	if (std::shared_ptr<ARDOUR::MonitorControl> mon = route->monitoring_control ()) {
		const int mv = static_cast<int> (mon->get_value ());
		ss << "\"" << (mv == ARDOUR::MonitorInput ? "input" : (mv == ARDOUR::MonitorDisk ? "disk" : "auto")) << "\"";
	} else {
		ss << "null";
	}

	ss << ",\"recEnabled\":";
	if (rec_enable) {
		ss << (rec_enable->get_value () > 0.5 ? "true" : "false");
	} else {
		ss << "null";
	}

	ss << ",\"recSafe\":";
	if (rec_safe) {
		ss << (rec_safe->get_value () > 0.5 ? "true" : "false");
	} else {
		ss << "null";
	}

	ss << ",\"delayMs\":" << route->track_delay_ms ();

	ss << ",\"sends\":" << send_list_json (route);
	ss << ",\"plugins\":" << plugin_list_json (route);

	/* Hypnomix control truth: per-control automation state map (gain, trim, pan, mute, sends, plug-in lanes). */
	ss << ",\"automation\":{";
	bool first_auto = true;
	auto emit_auto_entry = [&ss, &first_auto] (const char* key, const std::shared_ptr<ARDOUR::AutomationControl>& ctl) {
		if (!ctl) {
			return;
		}
		if (!first_auto) {
			ss << ",";
		}
		first_auto = false;
		ss << "\"" << key << "\":" << hx_control_automation_json (ctl);
	};
	emit_auto_entry ("gain", gain);
	emit_auto_entry ("trim", route->trim_control ());
	emit_auto_entry ("pan_azimuth", pan);
	emit_auto_entry ("pan_width", route->pan_width_control ());
	emit_auto_entry ("mute", mute);

	if (!first_auto) {
		ss << ",";
	}
	first_auto = false;
	ss << "\"sends\":[";
	for (uint32_t i = 0;; ++i) {
		std::shared_ptr<ARDOUR::Processor> p = route->nth_send (i);
		if (!p) {
			break;
		}
		std::shared_ptr<ARDOUR::AutomationControl> sg = route->send_level_controllable (i);
		if (i > 0) {
			ss << ",";
		}
		ss << "{\"index\":" << i
		   << ",\"automation\":\"" << hx_control_auto_state_str (sg) << "\""
		   << ",\"has_events\":" << (hx_control_has_events (sg) ? "true" : "false")
		   << "}";
	}
	ss << "],\"plugins\":[";
	bool first_pl = true;
	for (uint32_t i = 0;; ++i) {
		std::shared_ptr<ARDOUR::Processor> p = route->nth_plugin (i);
		if (!p) {
			break;
		}
		if (!p->display_to_user ()) {
			continue;
		}
		std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (p);
		if (!pi || !pi->plugin ()) {
			continue;
		}
		std::shared_ptr<ARDOUR::Plugin> pip = pi->plugin ();
		for (uint32_t ppi = 0; ppi < pip->parameter_count (); ++ppi) {
			bool           ok  = false;
			const uint32_t cid = pip->nth_parameter (ppi, ok);
			if (!ok || !pip->parameter_is_input (cid) || !pip->parameter_is_control (cid)) {
				continue;
			}
			const Evoral::Parameter                    param (ARDOUR::PluginAutomation, 0, cid);
			std::shared_ptr<ARDOUR::AutomationControl> ac = pi->automation_control (param);
			if (!ac || (ac->flags () & PBD::Controllable::NotAutomatable) || !ac->alist ()) {
				continue;
			}
			if (ac->automation_state () == ARDOUR::Off && ac->alist ()->empty ()) {
				continue;
			}
			const std::string label = pip->describe_parameter (param);
			if (label == "hidden") {
				continue;
			}
			if (!first_pl) {
				ss << ",";
			}
			first_pl = false;
			ss << "{\"pluginIndex\":" << i
			   << ",\"parameterIndex\":" << ppi
			   << ",\"controlId\":" << cid
			   << ",\"label\":\"" << json_escape (label) << "\""
			   << ",\"automation\":\"" << hx_control_auto_state_str (ac) << "\""
			   << ",\"has_events\":" << (hx_control_has_events (ac) ? "true" : "false")
			   << "}";
		}
	}
	ss << "]}}";

	return ss.str ();
}

static std::string
hx_region_source_json (const std::shared_ptr<ARDOUR::AudioRegion>& ar)
{
	if (!ar) {
		return std::string ();
	}
	const uint32_t     n_ch = ar->n_channels ();
	std::ostringstream ss;
	ss << ",\"sourceFiles\":[";
	for (uint32_t k = 0; k < n_ch; ++k) {
		std::shared_ptr<ARDOUR::Source> src = ar->source (k);
		std::string                     p;
		if (src) {
			std::shared_ptr<ARDOUR::FileSource> fs = std::dynamic_pointer_cast<ARDOUR::FileSource> (src);
			p                                      = fs ? std::string (fs->path ()) : std::string (src->name ());
		}
		ss << (k ? "," : "") << "\"" << json_escape (p) << "\"";
	}
	ss << "]"
	   << ",\"sourceStartSamples\":" << ar->start_sample ()
	   << ",\"sourceLengthSamples\":" << ar->length_samples ()
	   << ",\"sourceChannels\":" << n_ch
	   << ",\"sourceFileLengthSamples\":" << (n_ch > 0 ? ar->source_length (0).samples () : 0);
	return ss.str ();
}

static std::string
playlist_regions_json (const std::shared_ptr<ARDOUR::Playlist>& playlist, bool include_hidden)
{
	std::vector<std::shared_ptr<ARDOUR::Region>> regions;
	const ARDOUR::RegionList&                    all_regions = playlist->region_list_property ().rlist ();
	for (ARDOUR::RegionList::const_iterator it = all_regions.begin (); it != all_regions.end (); ++it) {
		if (!*it) {
			continue;
		}
		if (!include_hidden && (*it)->hidden ()) {
			continue;
		}
		regions.push_back (*it);
	}

	std::sort (
	    regions.begin (),
	    regions.end (),
	    [] (const std::shared_ptr<ARDOUR::Region>& a, const std::shared_ptr<ARDOUR::Region>& b) {
		    if (a->position_sample () != b->position_sample ()) {
			    return a->position_sample () < b->position_sample ();
		    }
		    if (a->length_samples () != b->length_samples ()) {
			    return a->length_samples () < b->length_samples ();
		    }
		    return a->id () < b->id ();
	    });

	std::ostringstream ss;
	ss << "[";
	for (size_t i = 0; i < regions.size (); ++i) {
		const std::shared_ptr<ARDOUR::Region>& region = regions[i];
		if (i > 0) {
			ss << ",";
		}

		const samplepos_t start_sample = region->position_sample ();
		const samplepos_t end_sample   = start_sample + region->length_samples ();

		ss << "{\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
		   << ",\"name\":\"" << json_escape (region->name ()) << "\""
		   << ",\"type\":\"" << region->data_type ().to_string () << "\""
		   << ",\"startSample\":" << start_sample
		   << ",\"endSample\":" << end_sample
		   << ",\"lengthSamples\":" << region->length_samples ()
		   << ",\"startBbt\":" << bbt_json_at_sample (start_sample)
		   << ",\"endBbt\":" << bbt_json_at_sample (end_sample)
		   << ",\"hidden\":" << (region->hidden () ? "true" : "false")
		   << ",\"muted\":" << (region->muted () ? "true" : "false")
		   << ",\"locked\":" << (region->locked () ? "true" : "false")
		   << ",\"positionLocked\":" << (region->position_locked () ? "true" : "false");
		if (const std::shared_ptr<ARDOUR::AudioRegion> ar = std::dynamic_pointer_cast<ARDOUR::AudioRegion> (region)) {
			ss << hx_region_source_json (ar);
		}
		ss << "}";
	}
	ss << "]";
	return ss.str ();
}

static bool
resolve_audio_region_argument_or_selected_at_playhead (
    ARDOUR::Session&                      session,
    const pt::ptree&                      root,
    const std::string&                    args_path,
    std::shared_ptr<ARDOUR::Region>&      region,
    std::shared_ptr<ARDOUR::AudioRegion>& audio_region,
    std::string&                          resolved_via,
    std::string&                          error)
{
	if (!resolve_region_argument_or_selected_at_playhead (session, root, args_path, region, resolved_via, error)) {
		return false;
	}

	audio_region = std::dynamic_pointer_cast<ARDOUR::AudioRegion> (region);
	if (!audio_region) {
		error = "Region is not an audio region";
		return false;
	}

	return true;
}

static double
safe_region_gain_db (double linear_gain)
{
	const double magnitude = std::fabs (linear_gain);
	if (magnitude <= 0.0 || !std::isfinite (magnitude)) {
		return -193.0;
	}

	double db = accurate_coefficient_to_dB (magnitude);
	if (!std::isfinite (db)) {
		db = -193.0;
	}
	return db;
}

static std::string
region_info_json (
    const std::shared_ptr<ARDOUR::Region>& region,
    const std::string&                     resolved_via,
    bool                                   include_analysis,
    const std::optional<double>&           maximum_amplitude,
    const std::optional<double>&           rms)
{
	const samplepos_t                          start_sample = region->position_sample ();
	const samplepos_t                          end_sample   = start_sample + region->length_samples ();
	const std::shared_ptr<ARDOUR::Playlist>    playlist     = region->playlist ();
	const std::shared_ptr<ARDOUR::AudioRegion> audio_region = std::dynamic_pointer_cast<ARDOUR::AudioRegion> (region);

	std::ostringstream ss;
	ss << "{\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
	   << ",\"name\":\"" << json_escape (region->name ()) << "\""
	   << ",\"type\":\"" << json_escape (region->data_type ().to_string ()) << "\""
	   << ",\"resolvedVia\":\"" << json_escape (resolved_via) << "\"";

	if (playlist) {
		ss << ",\"playlistId\":\"" << json_escape (playlist->id ().to_s ()) << "\"";
	} else {
		ss << ",\"playlistId\":null";
	}

	ss << ",\"startSample\":" << start_sample
	   << ",\"endSample\":" << end_sample
	   << ",\"lengthSamples\":" << region->length_samples ()
	   << ",\"startBbt\":" << bbt_json_at_sample (start_sample)
	   << ",\"endBbt\":" << bbt_json_at_sample (end_sample)
	   << ",\"hidden\":" << (region->hidden () ? "true" : "false")
	   << ",\"muted\":" << (region->muted () ? "true" : "false")
	   << ",\"locked\":" << (region->locked () ? "true" : "false")
	   << ",\"positionLocked\":" << (region->position_locked () ? "true" : "false")
	   << ",\"isAudio\":" << (audio_region ? "true" : "false")
	   << ",\"includeAnalysis\":" << (include_analysis ? "true" : "false");

	if (audio_region) {
		const double scale_amplitude = audio_region->scale_amplitude ();
		const double magnitude       = std::fabs (scale_amplitude);
		ss << ",\"audio\":{\"scaleAmplitude\":" << scale_amplitude
		   << ",\"gainLinearAbs\":" << magnitude
		   << ",\"gainDb\":" << safe_region_gain_db (scale_amplitude)
		   << ",\"polarityInverted\":" << (scale_amplitude < 0.0 ? "true" : "false");

		if (include_analysis) {
			ss << ",\"maximumAmplitude\":";
			if (maximum_amplitude && std::isfinite (*maximum_amplitude) && *maximum_amplitude >= 0.0) {
				ss << *maximum_amplitude;
			} else {
				ss << "null";
			}
			ss << ",\"rms\":";
			if (rms && std::isfinite (*rms) && *rms >= 0.0) {
				ss << *rms;
			} else {
				ss << "null";
			}
		}

		ss << "}";
	} else {
		ss << ",\"audio\":null";
	}

	ss << "}";
	return ss.str ();
}

/* ------------------------------------------------------------------------
 * Hypnomix: tools for the web UI and the Assistant
 * (session/import_audio, region/get_peaks, meters/get, region/set_fades,
 *  region/set_envelope, region/mute, region/remove, track/set_color,
 *  track/reorder, track/remove, session/export_mix, export/status,
 *  session/list_snapshots).
 *
 * Threading: libwebsockets runs every request on the MCP service thread. Anything
 * that changes the session (adds tracks, edits playlists, undo history, removes
 * routes, starts an export) is handed to the session's UI event loop with
 * hx_run_on_ui () and the service thread waits for the answer, so these edits
 * happen on the same thread as the editor's own. Read-only tools (peaks,
 * meters, snapshot list, export status) run on the service thread, the way the
 * GTK waveform and meter threads read the same data. Without an event loop
 * (headless) the work runs inline.
 * ------------------------------------------------------------------------ */

typedef ARDOUR::samplecnt_t samplecnt_t;

struct HxUiCall {
	std::mutex              m;
	std::condition_variable cv;
	bool                    done      = false;
	bool                    abandoned = false; /* the waiter gave up: do not run (the session may be gone) */
	std::string             result;
};

/* set by MCPHttpServer::stop () before it joins the service thread (on the UI thread),
 * so service-thread waits on the UI thread give up instead of stalling the join */
static std::atomic<bool> hx_stopping (false);

static std::string
hx_guarded (const std::string& id, const std::function<std::string ()>& fn)
{
	try {
		return fn ();
	} catch (std::exception const& e) {
		return jsonrpc_error (id, -32603, std::string ("Internal error: ") + e.what ());
	} catch (...) {
		return jsonrpc_error (id, -32603, "Internal error");
	}
}

static std::string
hx_run_on_ui (PBD::EventLoop* loop, const std::string& id, int timeout_ms, std::function<std::string ()> fn)
{
	if (!loop) {
		return hx_guarded (id, fn);
	}

	std::shared_ptr<HxUiCall> call (new HxUiCall);

	const bool queued = loop->call_slot (MISSING_INVALIDATOR, [call, id, fn] () {
		{
			std::lock_guard<std::mutex> lk (call->m);
			if (call->abandoned) {
				return;
			}
		}
		std::string r = hx_guarded (id, fn);
		{
			std::lock_guard<std::mutex> lk (call->m);
			call->result = r;
			call->done   = true;
		}
		call->cv.notify_all ();
	});

	if (!queued) {
		return hx_guarded (id, fn);
	}

	std::unique_lock<std::mutex> lk (call->m);
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (timeout_ms);
	while (!call->done) {
		if (hx_stopping.load () || std::chrono::steady_clock::now () >= deadline) {
			call->abandoned = true;
			return jsonrpc_error (id, -32001, "Timed out waiting for the session's UI thread (it may be busy, e.g. a modal dialog, or the session is closing); the change was not applied unless it had already started");
		}
		call->cv.wait_for (lk, std::chrono::milliseconds (100));
	}
	return call->result;
}

/* Hypnomix: the transport tools are requests to the process thread. A stop is
 * done only when the state machine is Stopped and the butler has finished its
 * non-realtime half (non_realtime_stop shuts every cue slot down, so a launch
 * sent before that is lost). These waits poll from the MCP service thread; the
 * stop itself runs in the process and butler threads, which never wait on this
 * thread or on the UI event loop.
 */
static bool
hx_transport_stop_settled (ARDOUR::Session& session)
{
	return session.transport_stopped () && !session.transport_locating () && !session.transport_work_pending ();
}

static bool
hx_wait_transport (std::function<bool ()> done, int timeout_ms)
{
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (timeout_ms);
	while (!done ()) {
		if (hx_stopping.load () || std::chrono::steady_clock::now () >= deadline) {
			return done ();
		}
		std::this_thread::sleep_for (std::chrono::milliseconds (5));
	}
	return true;
}

/* Hypnomix: wait until the process thread has run two full cycles (bounded). A transport request is queued
 * for the next cycle; until then the state still reads as before the request (a stop sent right after a play
 * reads "stopped" while the play is still in the queue, and the stop then lands after the caller moved on). */
static void
hx_wait_process_cycles (int timeout_ms)
{
	ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
	if (!ae || !ae->running ()) {
		return;
	}
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (timeout_ms);
	samplecnt_t last = ae->processed_samples ();
	int changes = 0;
	while (changes < 2 && !hx_stopping.load () && std::chrono::steady_clock::now () < deadline) {
		std::this_thread::sleep_for (std::chrono::milliseconds (1));
		const samplecnt_t now = ae->processed_samples ();
		if (now != last) {
			last = now;
			++changes;
		}
	}
}

/* a stop that is still under way (declicking, or its butler work queued) */
static bool
hx_wait_pending_stop (ARDOUR::Session& session, int timeout_ms)
{
	if (!session.transport_stopped_or_stopping () || hx_transport_stop_settled (session)) {
		return true;
	}
	return hx_wait_transport ([&session] () { return !session.transport_stopped_or_stopping () || hx_transport_stop_settled (session); }, timeout_ms);
}

static std::string
hx_result (const std::string& id, const std::string& text, const std::string& structured)
{
	return jsonrpc_result (id, std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + json_escape (text) + "\"}],\"structuredContent\":" + structured + "}");
}

static const pt::ptree*
hx_arg_node (const pt::ptree& root, std::initializer_list<const char*> keys)
{
	boost::optional<const pt::ptree&> args = root.get_child_optional ("params.arguments");
	if (!args) {
		return 0;
	}
	for (const char* k : keys) {
		pt::ptree::const_assoc_iterator it = args->find (k);
		if (it != args->not_found ()) {
			return &it->second;
		}
	}
	return 0;
}

static std::optional<std::string>
hx_arg_string (const pt::ptree& root, std::initializer_list<const char*> keys)
{
	const pt::ptree* n = hx_arg_node (root, keys);
	if (!n || !n->empty ()) {
		return std::nullopt;
	}
	return n->data ();
}

/* false if the argument is present but not a finite number */
static bool
hx_arg_number (const pt::ptree& root, std::initializer_list<const char*> keys, std::optional<double>& out)
{
	out = std::nullopt;
	const pt::ptree* n = hx_arg_node (root, keys);
	if (!n) {
		return true;
	}
	if (!n->empty ()) {
		return false;
	}
	const std::string& s = n->data ();
	if (s.empty () || s == "null") {
		return true;
	}
	char*        end = 0;
	const double v   = std::strtod (s.c_str (), &end);
	if (!end || *end != '\0' || !std::isfinite (v)) {
		return false;
	}
	out = v;
	return true;
}

static bool
hx_arg_bool (const pt::ptree& root, std::initializer_list<const char*> keys, bool dflt)
{
	std::optional<std::string> s = hx_arg_string (root, keys);
	if (!s) {
		return dflt;
	}
	if (*s == "true" || *s == "1") {
		return true;
	}
	if (*s == "false" || *s == "0") {
		return false;
	}
	return dflt;
}

static std::string
hx_db_json (float db)
{
	if (!std::isfinite (db) || db < -192.f) {
		return "null";
	}
	char buf[32];
	snprintf (buf, sizeof (buf), "%.2f", db);
	return buf;
}

static std::shared_ptr<ARDOUR::AudioRegion>
hx_audio_region (const pt::ptree& root, std::string& err)
{
	std::optional<std::string> rid = hx_arg_string (root, { "region_id", "regionId" });
	if (!rid || rid->empty ()) {
		err = "Missing region_id";
		return std::shared_ptr<ARDOUR::AudioRegion> ();
	}
	std::shared_ptr<ARDOUR::Region> r = region_by_mcp_id (*rid);
	if (!r) {
		err = "Region not found";
		return std::shared_ptr<ARDOUR::AudioRegion> ();
	}
	std::shared_ptr<ARDOUR::AudioRegion> ar = std::dynamic_pointer_cast<ARDOUR::AudioRegion> (r);
	if (!ar) {
		err = "Region is not an audio region";
	}
	return ar;
}

static std::string
hx_route_id_arg (const pt::ptree& root)
{
	std::optional<std::string> s = hx_arg_string (root, { "track_id", "trackId", "id" });
	return s ? *s : std::string ();
}

/* ---- session/import_audio -------------------------------------------- */

static std::string
hx_session_import_audio (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const pt::ptree* pn = hx_arg_node (root, { "paths" });
	if (!pn || pn->empty ()) {
		return jsonrpc_error (id, -32602, "Missing paths (an array of absolute audio file paths)");
	}

	std::vector<std::string> paths;
	for (pt::ptree::const_iterator i = pn->begin (); i != pn->end (); ++i) {
		paths.push_back (i->second.data ());
	}

	std::vector<std::string> names;
	if (const pt::ptree* nn = hx_arg_node (root, { "names" })) {
		for (pt::ptree::const_iterator i = nn->begin (); i != nn->end (); ++i) {
			names.push_back (i->second.data ());
		}
	}

	const std::string mode = hx_arg_string (root, { "mode" }).value_or ("new_tracks");
	if (mode != "new_tracks" && mode != "to_track") {
		return jsonrpc_error (id, -32602, "mode must be \"new_tracks\" or \"to_track\"");
	}

	const std::string track_id = hx_route_id_arg (root);
	if (mode == "to_track") {
		if (track_id.empty ()) {
			return jsonrpc_error (id, -32602, "mode \"to_track\" needs track_id");
		}
		if (!std::dynamic_pointer_cast<ARDOUR::AudioTrack> (route_by_mcp_id (session, track_id))) {
			return jsonrpc_error (id, -32602, "track_id is not an audio track in this session");
		}
	}

	std::optional<double> pos_opt;
	if (!hx_arg_number (root, { "position_samples", "positionSamples" }, pos_opt) || (pos_opt && *pos_opt < 0)) {
		return jsonrpc_error (id, -32602, "position_samples must be a number >= 0");
	}
	const samplepos_t position = pos_opt ? (samplepos_t) llround (*pos_opt) : 0;

	for (std::vector<std::string>::const_iterator p = paths.begin (); p != paths.end (); ++p) {
		if (p->empty () || !Glib::path_is_absolute (*p)) {
			return jsonrpc_error (id, -32602, std::string ("Not an absolute path: ") + *p);
		}
		if (!Glib::file_test (*p, Glib::FILE_TEST_IS_REGULAR)) {
			return jsonrpc_error (id, -32602, std::string ("File not found: ") + *p);
		}
		if (ARDOUR::SMFSource::safe_midi_file_extension (*p)) {
			return jsonrpc_error (id, -32602, std::string ("MIDI files are not handled by session_import_audio: ") + *p);
		}
	}

	/* 1. copy (and sample-rate convert) each file into the session's sound folder,
	 * off the UI thread, as the editor's import thread does. One file per call so
	 * each file's channel sources stay together. */
	std::vector<ARDOUR::SourceList> per_file;
	std::vector<std::string>        failed;
	{
		ARDOUR::Session::StateProtector sp (&session);
		for (std::vector<std::string>::const_iterator p = paths.begin (); p != paths.end (); ++p) {
			ARDOUR::ImportStatus status;
			status.paths.push_back (*p);
			status.current                 = 1;
			status.total                   = 1;
			status.quality                 = ARDOUR::SrcBest;
			status.freeze                  = false;
			status.replace_existing_source = false;
			status.split_midi_channels     = false;
			status.import_markers          = false;
			status.midi_track_name_source  = ARDOUR::SMFTrackNumber;
			status.all_done                = false;
			status.done                    = false;
			status.cancel                  = false;

			session.import_files (status);

			ARDOUR::SourceList srcs;
			if (!status.cancel) {
				for (ARDOUR::SourceList::const_iterator s = status.sources.begin (); s != status.sources.end (); ++s) {
					if (std::dynamic_pointer_cast<ARDOUR::AudioSource> (*s) && !(*s)->empty ()) {
						srcs.push_back (*s);
					}
				}
			}
			if (srcs.empty ()) {
				failed.push_back (*p);
			}
			per_file.push_back (srcs);
		}
	}

	if (failed.size () == paths.size ()) {
		return jsonrpc_error (id, -32000, "Import failed for every file (unreadable or unsupported audio)");
	}

	/* 2. make regions and tracks on the UI thread, as one undo step for the playlist edits */
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 60000, [sess, id, paths, names, mode, track_id, position, per_file, failed] () -> std::string {
		ARDOUR::Session& s = *sess;

		std::shared_ptr<ARDOUR::AudioTrack> target;
		if (mode == "to_track") {
			target = std::dynamic_pointer_cast<ARDOUR::AudioTrack> (route_by_mcp_id (s, track_id));
			if (!target) {
				return jsonrpc_error (id, -32602, "track_id is not an audio track in this session");
			}
		}

		std::ostringstream items;
		std::vector<std::string> fail = failed;
		samplepos_t pos       = position;
		bool        in_cmd    = false;
		int         n_ok      = 0;

		for (size_t i = 0; i < paths.size (); ++i) {
			const ARDOUR::SourceList& srcs = per_file[i];
			if (srcs.empty ()) {
				continue;
			}

			std::string region_name = ARDOUR::region_name_from_path (paths[i], srcs.size () > 1, false);
			while (ARDOUR::RegionFactory::region_by_name (region_name)) {
				region_name = ARDOUR::bump_name_once (region_name, '.');
			}

			PBD::PropertyList plist;
			plist.add (ARDOUR::Properties::start, Temporal::timepos_t (Temporal::AudioTime));
			plist.add (ARDOUR::Properties::length, srcs[0]->length ());
			plist.add (ARDOUR::Properties::name, region_name);
			plist.add (ARDOUR::Properties::layer, 0);
			plist.add (ARDOUR::Properties::whole_file, true);
			plist.add (ARDOUR::Properties::external, true);
			plist.add (ARDOUR::Properties::opaque, true);

			std::shared_ptr<ARDOUR::Region> whole = ARDOUR::RegionFactory::create (srcs, plist);
			if (!whole) {
				fail.push_back (paths[i]);
				continue;
			}
			std::shared_ptr<ARDOUR::Region> region (ARDOUR::RegionFactory::create (whole, whole->derive_properties ()));

			std::shared_ptr<ARDOUR::AudioTrack> track = target;
			if (!track) {
				const uint32_t in_chans  = srcs.size ();
				uint32_t       out_chans = in_chans;
				if ((ARDOUR::Config->get_output_auto_connect () & ARDOUR::AutoConnectMaster) && s.master_out ()) {
					out_chans = s.master_out ()->n_inputs ().n_audio ();
				}
				ARDOUR::AudioTrackList at (s.new_audio_track (in_chans, out_chans, std::shared_ptr<ARDOUR::RouteGroup> (), 1, std::string (),
				                                              ARDOUR::PresentationInfo::max_order, ARDOUR::Normal, true, false));
				if (at.empty ()) {
					fail.push_back (paths[i]);
					continue;
				}
				track = at.front ();
				if (ARDOUR::Config->get_strict_io ()) {
					track->set_strict_io (true);
				}
				std::string tname = (i < names.size () && !names[i].empty ()) ? names[i] : std::string (PBD::basename_nosuffix (paths[i]));
				track->set_name (tname);
			}

			if (!in_cmd) {
				/* Operations::insert_file (as the editor's import) also makes the session
				 * range grow to cover the new regions */
				s.begin_reversible_command (Operations::insert_file);
				in_cmd = true;
			}
			std::shared_ptr<ARDOUR::Playlist> pl = track->playlist ();
			pl->clear_changes ();
			pl->add_region (region, Temporal::timepos_t (pos));
			s.add_command (new PBD::StatefulDiffCommand (pl));

			if (n_ok++) {
				items << ",";
			}
			items << "{\"path\":\"" << json_escape (paths[i]) << "\""
			      << ",\"trackId\":\"" << json_escape (track->id ().to_s ()) << "\""
			      << ",\"trackName\":\"" << json_escape (track->name ()) << "\""
			      << ",\"newTrack\":" << (target ? "false" : "true")
			      << ",\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
			      << ",\"regionName\":\"" << json_escape (region->name ()) << "\""
			      << ",\"positionSample\":" << region->position_sample ()
			      << ",\"lengthSamples\":" << region->length_samples ()
			      << ",\"channels\":" << srcs.size () << ",\"sourceFiles\":[";
			for (size_t k = 0; k < srcs.size (); ++k) {
				std::shared_ptr<ARDOUR::FileSource> fs = std::dynamic_pointer_cast<ARDOUR::FileSource> (srcs[k]);
				items << (k ? "," : "") << "\"" << json_escape (fs ? std::string (fs->path ()) : std::string (srcs[k]->name ())) << "\"";
			}
			items << "]}";

			if (target) {
				pos += region->length_samples ();
			}
		}

		if (in_cmd) {
			s.commit_reversible_command ();
		}

		for (size_t i = 0; i < per_file.size (); ++i) {
			for (ARDOUR::SourceList::const_iterator x = per_file[i].begin (); x != per_file[i].end (); ++x) {
				ARDOUR::SourceFactory::setup_peakfile (*x, true);
			}
		}

		if (n_ok == 0) {
			return jsonrpc_error (id, -32000, "Import failed: no regions could be created");
		}

		std::ostringstream st;
		st << "{\"mode\":\"" << mode << "\",\"imported\":[" << items.str () << "],\"failed\":" << json_string_array (fail)
		   << ",\"undoable\":\"the playlist edits are one undo step (insert file); new tracks are not removed by undo\"}";
		return hx_result (id, string_compose ("Imported %1 file(s)", n_ok), st.str ());
	});
}

/* ---- region/get_peaks ------------------------------------------------- */

static std::string
hx_region_get_peaks (const pt::ptree& root, const std::string& id)
{
	std::string err;
	std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (root, err);
	if (!ar) {
		return jsonrpc_error (id, -32602, err);
	}

	std::optional<double> width, spp, chan, start_opt, len_opt;
	if (!hx_arg_number (root, { "width_px", "widthPx" }, width) || !hx_arg_number (root, { "samples_per_pixel", "samplesPerPixel" }, spp) || !hx_arg_number (root, { "channel" }, chan) || !hx_arg_number (root, { "start_samples", "startSamples" }, start_opt) || !hx_arg_number (root, { "length_samples", "lengthSamples" }, len_opt)) {
		return jsonrpc_error (id, -32602, "width_px, samples_per_pixel, channel, start_samples and length_samples must be numbers");
	}
	if (!width && !spp) {
		return jsonrpc_error (id, -32602, "Provide width_px or samples_per_pixel");
	}

	const samplecnt_t rlen  = ar->length_samples ();
	const samplecnt_t start = start_opt ? (samplecnt_t) llround (*start_opt) : 0;
	if (start < 0 || start >= rlen) {
		return jsonrpc_error (id, -32602, "start_samples must be inside the region (0 .. length-1)");
	}
	/* compare as doubles first: a huge length_samples overflows start + cnt */
	if (len_opt && (*len_opt < 1 || *len_opt > (double) (rlen - start))) {
		return jsonrpc_error (id, -32602, "length_samples must be > 0 and end inside the region");
	}
	samplecnt_t cnt = len_opt ? (samplecnt_t) llround (*len_opt) : (rlen - start);
	if (cnt <= 0 || cnt > rlen - start) {
		return jsonrpc_error (id, -32602, "length_samples must be > 0 and end inside the region");
	}

	double      samples_per_pixel;
	samplecnt_t npeaks;
	if (width) {
		if (*width < 1) {
			return jsonrpc_error (id, -32602, "width_px must be >= 1");
		}
		if (*width > 40000) {
			return jsonrpc_error (id, -32602, "Too many peaks requested (max 40000 per call)");
		}
		npeaks            = (samplecnt_t) llround (*width);
		samples_per_pixel = (double) cnt / (double) npeaks;
	} else {
		if (*spp < 1) {
			return jsonrpc_error (id, -32602, "samples_per_pixel must be >= 1");
		}
		samples_per_pixel = *spp;
		npeaks            = (samplecnt_t) std::ceil ((double) cnt / samples_per_pixel);
	}
	if (npeaks > 40000) {
		return jsonrpc_error (id, -32602, "Too many peaks requested (max 40000 per call)");
	}
	if (samples_per_pixel < 1.0) {
		samples_per_pixel = 1.0;
	}

	const uint32_t nchan = ar->n_channels ();
	uint32_t       c0 = 0, c1 = nchan;
	if (chan) {
		if (*chan < 0 || *chan >= nchan) {
			return jsonrpc_error (id, -32602, string_compose ("channel must be 0 .. %1", nchan - 1));
		}
		c0 = (uint32_t) *chan;
		c1 = c0 + 1;
	}
	/* the HTTP layer cuts responses over ~2 MiB (one lws_write), so keep the
	 * JSON well under that: at most 40000 [min,max] pairs over all channels (the text mirror doubles the size) */
	if (npeaks * (samplecnt_t) (c1 - c0) > 40000) {
		return jsonrpc_error (id, -32602, string_compose ("Too many peaks requested: width x channels must be <= 40000 (here %1 x %2); ask for one channel or a sub-range", npeaks, c1 - c0));
	}

	std::vector<ARDOUR::PeakData> buf (npeaks);
	std::ostringstream            st;
	st << "{\"regionId\":\"" << json_escape (ar->id ().to_s ()) << "\""
	   << ",\"channelsInRegion\":" << nchan
	   << ",\"startSamples\":" << start
	   << ",\"lengthSamples\":" << cnt
	   << ",\"samplesPerPixel\":" << samples_per_pixel
	   << ",\"npeaks\":" << npeaks
	   << ",\"includesRegionGain\":true,\"includesFadesAndEnvelope\":false"
	   << ",\"channels\":[";

	/* while a peak file is still being built, read_peaks () returns zeros, not an error: a fresh import would
	 * draw as silence. Say "not ready" instead, so clients retry. */
	for (uint32_t c = c0; c < c1; ++c) {
		std::shared_ptr<ARDOUR::AudioSource> src = ar->audio_source (c);
		if (src && !src->peaks_built ()) {
			return jsonrpc_error (id, -32002, "Peaks are not ready for this region yet (the peak file is still being built); try again shortly");
		}
	}

	char num[48];
	for (uint32_t c = c0; c < c1; ++c) {
		std::fill (buf.begin (), buf.end (), ARDOUR::PeakData ());
		const samplecnt_t got = ar->read_peaks (buf.data (), npeaks, ar->start_sample () + start, cnt, c, samples_per_pixel);
		if (got <= 0) {
			return jsonrpc_error (id, -32002, "Peaks are not ready for this region yet (the peak file is still being built); try again shortly");
		}
		st << (c > c0 ? "," : "") << "{\"channel\":" << c << ",\"peaks\":[";
		for (samplecnt_t k = 0; k < got; ++k) {
			snprintf (num, sizeof (num), "%s[%.4f,%.4f]", k ? "," : "", std::isfinite (buf[k].min) ? buf[k].min : 0.f, std::isfinite (buf[k].max) ? buf[k].max : 0.f);   /* NaN/inf is not JSON */
			st << num;
		}
		st << "]}";
	}
	st << "]}";
	return hx_result (id, "Region peaks", st.str ());
}

/* ---- meters/get -------------------------------------------------------- */

static const char*
hx_meter_point_string (ARDOUR::MeterPoint mp)
{
	switch (mp) {
		case ARDOUR::MeterInput: return "input";
		case ARDOUR::MeterPreFader: return "pre_fader";
		case ARDOUR::MeterPostFader: return "post_fader";
		case ARDOUR::MeterOutput: return "output";
		case ARDOUR::MeterCustom: return "custom";
	}
	return "unknown";
}

static bool
hx_meter_has_rms (ARDOUR::MeterType t)
{
	return (t & (ARDOUR::MeterKrms | ARDOUR::MeterK20 | ARDOUR::MeterK14 | ARDOUR::MeterK12)) != 0;
}

static std::string
hx_route_meter_json (const std::shared_ptr<ARDOUR::Route>& route)
{
	std::shared_ptr<ARDOUR::PeakMeter> meter = route->peak_meter ();
	std::ostringstream                 ss;
	ss << "{\"id\":\"" << json_escape (route->id ().to_s ()) << "\",\"name\":\"" << json_escape (route->name ()) << "\"";
	if (!meter) {
		ss << ",\"channels\":[]}";
		return ss.str ();
	}
	const ARDOUR::MeterType type    = meter->meter_type ();
	const bool              has_rms = hx_meter_has_rms (type);
	const uint32_t          n_midi  = meter->input_streams ().n_midi ();
	const uint32_t          n_audio = meter->input_streams ().n_audio ();

	ss << ",\"meterPoint\":\"" << hx_meter_point_string (route->meter_point ()) << "\""
	   << ",\"meterType\":\"" << json_escape (enum_2_string (type)) << "\""
	   << ",\"rmsAvailable\":" << (has_rms ? "true" : "false");

	float peak_all = -std::numeric_limits<float>::infinity ();
	float max_all  = -std::numeric_limits<float>::infinity ();
	float rms_all  = -std::numeric_limits<float>::infinity ();
	ss << ",\"channels\":[";
	for (uint32_t c = 0; c < n_audio; ++c) {
		const float pk = meter->meter_level (n_midi + c, ARDOUR::MeterPeak);
		const float mx = meter->meter_level (n_midi + c, ARDOUR::MeterMaxPeak);
		peak_all       = std::max (peak_all, pk);
		max_all        = std::max (max_all, mx);
		ss << (c ? "," : "") << "{\"peakDb\":" << hx_db_json (pk) << ",\"maxPeakDb\":" << hx_db_json (mx);
		if (has_rms) {
			const float r = meter->meter_level (n_midi + c, ARDOUR::MeterKrms);
			rms_all       = std::max (rms_all, r);
			ss << ",\"rmsDb\":" << hx_db_json (r);
		} else {
			ss << ",\"rmsDb\":null";
		}
		ss << "}";
	}
	ss << "],\"peakDb\":" << hx_db_json (peak_all) << ",\"maxPeakDb\":" << hx_db_json (max_all)
	   << ",\"rmsDb\":" << (has_rms ? hx_db_json (rms_all) : std::string ("null")) << "}";
	return ss.str ();
}

static std::string
hx_meters_get (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::vector<std::shared_ptr<ARDOUR::Route>> routes;
	std::vector<std::string>                    missing;

	if (const pt::ptree* ids = hx_arg_node (root, { "route_ids", "routeIds" })) {
		for (pt::ptree::const_iterator i = ids->begin (); i != ids->end (); ++i) {
			std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (session, i->second.data ());
			if (r) {
				routes.push_back (r);
			} else {
				missing.push_back (i->second.data ());
			}
		}
	} else {
		std::shared_ptr<ARDOUR::RouteList const> rl = session.get_routes ();
		for (ARDOUR::RouteList::const_iterator i = rl->begin (); i != rl->end (); ++i) {
			if ((*i)->is_master () || (*i)->is_monitor () || (*i)->is_auditioner () || (*i)->is_surround_master ()) {
				continue;
			}
			routes.push_back (*i);
		}
		std::sort (routes.begin (), routes.end (), [] (std::shared_ptr<ARDOUR::Route> const& a, std::shared_ptr<ARDOUR::Route> const& b) {
			return a->presentation_info ().order () < b->presentation_info ().order ();
		});
	}

	if (hx_arg_bool (root, { "ensure_rms", "ensureRms" }, false)) {
		std::vector<std::shared_ptr<ARDOUR::Route>> all = routes;
		if (session.master_out ()) {
			all.push_back (session.master_out ());
		}
		std::string r = hx_run_on_ui (loop, id, 5000, [all, id] () -> std::string {
			for (auto const& rt : all) {
				if (rt->peak_meter () && !hx_meter_has_rms (rt->meter_type ())) {
					rt->set_meter_type (ARDOUR::MeterKrms);
				}
			}
			return std::string ();
		});
		if (!r.empty ()) {
			return r;
		}
	}

	std::ostringstream st;
	st << "{\"sample\":" << session.transport_sample ()
	   << ",\"rolling\":" << (session.transport_rolling () ? "true" : "false")
	   << ",\"routes\":[";
	for (size_t i = 0; i < routes.size (); ++i) {
		st << (i ? "," : "") << hx_route_meter_json (routes[i]);
	}
	st << "],\"master\":";
	if (session.master_out ()) {
		st << hx_route_meter_json (session.master_out ());
	} else {
		st << "null";
	}
	st << ",\"loudness\":null"
	   << ",\"loudnessNote\":\"Live loudness (momentary, short-term, integrated LUFS), true peak, correlation and bands are on the meter stream (meters_stream_info); session_export_mix reports a bounce's\""
	   << ",\"missing\":" << json_string_array (missing) << "}";
	return hx_result (id, "Meters", st.str ());
}

/* ---- region/set_fades, set_envelope, mute, remove ---------------------- */

static bool
hx_fade_shape (const std::string& s, ARDOUR::FadeShape& shape)
{
	if (s == "linear") {
		shape = ARDOUR::FadeLinear;
	} else if (s == "fast") {
		shape = ARDOUR::FadeFast;
	} else if (s == "slow") {
		shape = ARDOUR::FadeSlow;
	} else if (s == "constant_power" || s == "constantPower") {
		shape = ARDOUR::FadeConstantPower;
	} else if (s == "symmetric") {
		shape = ARDOUR::FadeSymmetric;
	} else {
		return false;
	}
	return true;
}

static std::string
hx_fades_json (const std::shared_ptr<ARDOUR::AudioRegion>& ar)
{
	std::ostringstream ss;
	ss << "{\"regionId\":\"" << json_escape (ar->id ().to_s ()) << "\""
	   << ",\"lengthSamples\":" << ar->length_samples ()
	   << ",\"fadeIn\":{\"lengthSamples\":" << ar->fade_in_length ().samples () << ",\"active\":" << (ar->fade_in_active () ? "true" : "false") << "}"
	   << ",\"fadeOut\":{\"lengthSamples\":" << ar->fade_out_length ().samples () << ",\"active\":" << (ar->fade_out_active () ? "true" : "false") << "}}";
	return ss.str ();
}

static std::string
hx_region_set_fades (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string err;
	if (!hx_audio_region (root, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	std::optional<double> fin, fout;
	if (!hx_arg_number (root, { "fade_in_samples", "fadeInSamples" }, fin) || !hx_arg_number (root, { "fade_out_samples", "fadeOutSamples" }, fout)) {
		return jsonrpc_error (id, -32602, "fade_in_samples and fade_out_samples must be numbers");
	}
	std::optional<std::string> shape_s     = hx_arg_string (root, { "shape" });
	std::optional<std::string> shape_in_s  = hx_arg_string (root, { "shape_in", "shapeIn" });
	std::optional<std::string> shape_out_s = hx_arg_string (root, { "shape_out", "shapeOut" });
	if (!shape_in_s) {
		shape_in_s = shape_s;
	}
	if (!shape_out_s) {
		shape_out_s = shape_s;
	}
	ARDOUR::FadeShape shape_in = ARDOUR::FadeLinear, shape_out = ARDOUR::FadeLinear;
	if ((shape_in_s && !hx_fade_shape (*shape_in_s, shape_in)) || (shape_out_s && !hx_fade_shape (*shape_out_s, shape_out))) {
		return jsonrpc_error (id, -32602, "shape must be one of linear, fast, slow, constant_power, symmetric");
	}
	if (!fin && !fout && !shape_in_s && !shape_out_s) {
		return jsonrpc_error (id, -32602, "Provide fade_in_samples, fade_out_samples and/or shape");
	}

	ARDOUR::Session* sess = &session;
	pt::ptree        args = root;
	return hx_run_on_ui (loop, id, 10000, [sess, args, id, fin, fout, shape_in_s, shape_out_s, shape_in, shape_out] () -> std::string {
		std::string err;
		std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (args, err);
		if (!ar) {
			return jsonrpc_error (id, -32602, err);
		}
		const samplecnt_t len = ar->length_samples ();
		if ((fin && (*fin < 0 || *fin > len)) || (fout && (*fout < 0 || *fout > len))) {
			return jsonrpc_error (id, -32602, "Fade lengths must be between 0 and the region length");
		}

		sess->begin_reversible_command ("set region fades");
		ar->clear_changes ();

		if (fin || shape_in_s) {
			std::shared_ptr<ARDOUR::AutomationList> al = ar->fade_in ();
			XMLNode&                                before = al->get_state ();
			const samplecnt_t                       l      = fin ? (samplecnt_t) llround (*fin) : ar->fade_in_length ().samples ();
			if (shape_in_s) {
				ar->set_fade_in (shape_in, std::max<samplecnt_t> (l, 1));
			} else {
				ar->set_fade_in_length (std::max<samplecnt_t> (l, 1));
			}
			ar->set_fade_in_active (l > 0);
			XMLNode& after = ar->fade_in ()->get_state ();
			sess->add_command (new MementoCommand<ARDOUR::AutomationList> (*ar->fade_in ().get (), &before, &after));
		}
		if (fout || shape_out_s) {
			std::shared_ptr<ARDOUR::AutomationList> al = ar->fade_out ();
			XMLNode&                                before = al->get_state ();
			const samplecnt_t                       l      = fout ? (samplecnt_t) llround (*fout) : ar->fade_out_length ().samples ();
			if (shape_out_s) {
				ar->set_fade_out (shape_out, std::max<samplecnt_t> (l, 1));
			} else {
				ar->set_fade_out_length (std::max<samplecnt_t> (l, 1));
			}
			ar->set_fade_out_active (l > 0);
			XMLNode& after = ar->fade_out ()->get_state ();
			sess->add_command (new MementoCommand<ARDOUR::AutomationList> (*ar->fade_out ().get (), &before, &after));
		}
		sess->add_command (new PBD::StatefulDiffCommand (ar));
		sess->commit_reversible_command ();

		return hx_result (id, "Region fades set", hx_fades_json (ar));
	});
}

static std::string
hx_envelope_points_json (const std::shared_ptr<ARDOUR::AutomationList>& env)
{
	std::ostringstream ss;
	ss << "[";
	bool first = true;
	for (Evoral::ControlList::const_iterator i = env->begin (); i != env->end (); ++i) {
		ss << (first ? "" : ",") << "[" << (*i)->when.samples () << "," << (*i)->value << "]";
		first = false;
	}
	ss << "]";
	return ss.str ();
}

static std::string
hx_region_set_envelope (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string err;
	std::shared_ptr<ARDOUR::AudioRegion> ar0 = hx_audio_region (root, err);
	if (!ar0) {
		return jsonrpc_error (id, -32602, err);
	}
	const pt::ptree* pn = hx_arg_node (root, { "points" });
	if (!pn || (pn->empty () && !pn->data ().empty ())) { /* missing, or a scalar instead of an array */
		return jsonrpc_error (id, -32602, "Missing points ([[t_samples, gain], ...], t relative to the region start, gain linear 0..2; [] resets)");
	}
	std::vector<std::pair<samplepos_t, double>> pts;
	const samplecnt_t                            len = ar0->length_samples ();
	for (pt::ptree::const_iterator i = pn->begin (); i != pn->end (); ++i) {
		std::vector<double> v;
		for (pt::ptree::const_iterator j = i->second.begin (); j != i->second.end (); ++j) {
			char*        end = 0;
			const double d   = std::strtod (j->second.data ().c_str (), &end);
			if (!end || *end != '\0' || !std::isfinite (d)) {
				return jsonrpc_error (id, -32602, "Each point must be [t_samples, gain] with numbers");
			}
			v.push_back (d);
		}
		if (v.size () != 2) {
			return jsonrpc_error (id, -32602, "Each point must be [t_samples, gain]");
		}
		if (v[0] < 0 || v[0] > len) {
			return jsonrpc_error (id, -32602, "Point time must be between 0 and the region length");
		}
		if (v[1] < 0 || v[1] > 2.0) {
			return jsonrpc_error (id, -32602, "Point gain must be linear 0 .. 2 (+6 dB)");
		}
		pts.push_back (std::make_pair ((samplepos_t) llround (v[0]), v[1]));
	}
	std::stable_sort (pts.begin (), pts.end (), [] (std::pair<samplepos_t, double> const& a, std::pair<samplepos_t, double> const& b) { return a.first < b.first; });

	ARDOUR::Session* sess = &session;
	pt::ptree        args = root;
	return hx_run_on_ui (loop, id, 10000, [sess, args, id, pts] () -> std::string {
		std::string err;
		std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (args, err);
		if (!ar) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::AutomationList> env = ar->envelope ();
		sess->begin_reversible_command ("set region envelope");
		ar->clear_changes ();
		XMLNode& before = env->get_state ();
		if (pts.empty ()) {
			ar->set_default_envelope ();
		} else {
			env->freeze ();
			env->clear ();
			for (auto const& p : pts) {
				env->fast_simple_add (Temporal::timepos_t (p.first), p.second);
			}
			env->thaw ();
		}
		ar->set_envelope_active (!pts.empty ());
		XMLNode& after = env->get_state ();
		sess->add_command (new MementoCommand<ARDOUR::AutomationList> (*env.get (), &before, &after));
		sess->add_command (new PBD::StatefulDiffCommand (ar));
		sess->commit_reversible_command ();

		std::ostringstream st;
		st << "{\"regionId\":\"" << json_escape (ar->id ().to_s ()) << "\""
		   << ",\"envelopeActive\":" << (ar->envelope_active () ? "true" : "false")
		   << ",\"points\":" << hx_envelope_points_json (env) << "}";
		return hx_result (id, pts.empty () ? "Region envelope reset" : "Region envelope set", st.str ());
	});
}

static std::string
hx_region_mute (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::optional<std::string> rid = hx_arg_string (root, { "region_id", "regionId" });
	if (!rid || !region_by_mcp_id (*rid)) {
		return jsonrpc_error (id, -32602, rid ? "Region not found" : "Missing region_id");
	}
	const bool       muted = hx_arg_bool (root, { "muted", "mute" }, true);
	ARDOUR::Session* sess  = &session;
	const std::string region_id = *rid;
	return hx_run_on_ui (loop, id, 10000, [sess, region_id, muted, id] () -> std::string {
		std::shared_ptr<ARDOUR::Region> r = region_by_mcp_id (region_id);
		if (!r) {
			return jsonrpc_error (id, -32602, "Region not found");
		}
		const bool changed = r->muted () != muted;
		if (changed) {
			sess->begin_reversible_command (muted ? "mute region" : "unmute region");
			r->clear_changes ();
			r->set_muted (muted);
			sess->add_command (new PBD::StatefulDiffCommand (r));
			sess->commit_reversible_command ();
		}
		std::ostringstream st;
		st << "{\"regionId\":\"" << json_escape (r->id ().to_s ()) << "\",\"muted\":" << (r->muted () ? "true" : "false")
		   << ",\"changed\":" << (changed ? "true" : "false") << "}";
		return hx_result (id, r->muted () ? "Region muted" : "Region unmuted", st.str ());
	});
}

static std::string
hx_region_remove (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::optional<std::string> rid = hx_arg_string (root, { "region_id", "regionId" });
	if (!rid || !region_by_mcp_id (*rid)) {
		return jsonrpc_error (id, -32602, rid ? "Region not found" : "Missing region_id");
	}
	ARDOUR::Session*  sess      = &session;
	const std::string region_id = *rid;
	return hx_run_on_ui (loop, id, 10000, [sess, region_id, id] () -> std::string {
		std::shared_ptr<ARDOUR::Region> r = region_by_mcp_id (region_id);
		if (!r) {
			return jsonrpc_error (id, -32602, "Region not found");
		}
		std::shared_ptr<ARDOUR::Playlist> pl = r->playlist ();
		if (!pl) {
			return jsonrpc_error (id, -32000, "Region is not on a playlist");
		}
		const std::string name = r->name ();
		sess->begin_reversible_command ("remove region");
		pl->clear_changes ();
		pl->remove_region (r);
		sess->add_command (new PBD::StatefulDiffCommand (pl));
		sess->commit_reversible_command ();
		std::ostringstream st;
		st << "{\"regionId\":\"" << json_escape (region_id) << "\",\"name\":\"" << json_escape (name) << "\",\"playlistId\":\""
		   << json_escape (pl->id ().to_s ()) << "\",\"removed\":true,\"undoable\":true}";
		return hx_result (id, "Region removed", st.str ());
	});
}

/* ---- track/set_color, reorder, remove ---------------------------------- */

static bool
hx_parse_color (std::string s, uint32_t& rgba)
{
	if (!s.empty () && s[0] == '#') {
		s = s.substr (1);
	}
	if (s.size () != 6) {
		return false;
	}
	for (char c : s) {
		if (!std::isxdigit ((unsigned char)c)) {
			return false;
		}
	}
	rgba = ((uint32_t)std::strtoul (s.c_str (), 0, 16) << 8) | 0xff;
	return true;
}

static std::string
hx_color_string (uint32_t rgba)
{
	char buf[16];
	snprintf (buf, sizeof (buf), "#%06x", (unsigned)((rgba >> 8) & 0xffffff));
	return buf;
}

static std::string
hx_track_set_color (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string rid = hx_route_id_arg (root);
	if (rid.empty () || !route_by_mcp_id (session, rid)) {
		return jsonrpc_error (id, -32602, rid.empty () ? "Missing track_id" : "Route not found");
	}
	uint32_t rgba = 0;
	if (!hx_parse_color (hx_arg_string (root, { "color" }).value_or (""), rgba)) {
		return jsonrpc_error (id, -32602, "color must be \"#rrggbb\"");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, rid, rgba, id] () -> std::string {
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, rid);
		if (!r) {
			return jsonrpc_error (id, -32602, "Route not found");
		}
		const uint32_t old = r->presentation_info ().color ();
		r->presentation_info ().set_color (rgba);
		std::ostringstream st;
		st << "{\"id\":\"" << json_escape (r->id ().to_s ()) << "\",\"name\":\"" << json_escape (r->name ()) << "\""
		   << ",\"previousColor\":\"" << hx_color_string (old) << "\",\"color\":\"" << hx_color_string (r->presentation_info ().color ()) << "\""
		   << ",\"undoable\":false}";
		return hx_result (id, "Track color set", st.str ());
	});
}

static std::vector<std::shared_ptr<ARDOUR::Route>>
hx_ordered_routes (ARDOUR::Session& session)
{
	std::vector<std::shared_ptr<ARDOUR::Route>> v;
	std::shared_ptr<ARDOUR::RouteList const>   rl = session.get_routes ();
	for (ARDOUR::RouteList::const_iterator i = rl->begin (); i != rl->end (); ++i) {
		if ((*i)->is_singleton () || (*i)->is_auditioner ()) {
			continue;
		}
		v.push_back (*i);
	}
	std::stable_sort (v.begin (), v.end (), [] (std::shared_ptr<ARDOUR::Route> const& a, std::shared_ptr<ARDOUR::Route> const& b) {
		return a->presentation_info ().order () < b->presentation_info ().order ();
	});
	return v;
}

static std::string
hx_track_reorder (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string     rid = hx_route_id_arg (root);
	std::optional<double> index;
	if (!hx_arg_number (root, { "index", "position" }, index)) {
		return jsonrpc_error (id, -32602, "index must be a number");
	}
	std::vector<std::string> order;
	if (const pt::ptree* on = hx_arg_node (root, { "order" })) {
		for (pt::ptree::const_iterator i = on->begin (); i != on->end (); ++i) {
			order.push_back (i->second.data ());
		}
	}
	if (order.empty () && (rid.empty () || !index)) {
		return jsonrpc_error (id, -32602, "Provide track_id + index (0-based), or order (array of route ids, top to bottom)");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, rid, index, order, id] () -> std::string {
		std::vector<std::shared_ptr<ARDOUR::Route>> cur = hx_ordered_routes (*sess);
		std::vector<std::shared_ptr<ARDOUR::Route>> next;

		if (!order.empty ()) {
			for (auto const& oid : order) {
				std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, oid);
				if (!r || std::find (cur.begin (), cur.end (), r) == cur.end ()) {
					return jsonrpc_error (id, -32602, std::string ("order has an unknown or non-reorderable route id: ") + oid);
				}
				if (std::find (next.begin (), next.end (), r) != next.end ()) {
					return jsonrpc_error (id, -32602, std::string ("order lists a route twice: ") + oid);
				}
				next.push_back (r);
			}
			/* routes not named keep their relative order, after the named ones */
			for (auto const& r : cur) {
				if (std::find (next.begin (), next.end (), r) == next.end ()) {
					next.push_back (r);
				}
			}
		} else {
			std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, rid);
			std::vector<std::shared_ptr<ARDOUR::Route>>::iterator it = std::find (cur.begin (), cur.end (), r);
			if (!r || it == cur.end ()) {
				return jsonrpc_error (id, -32602, "Route not found (or it is the master/monitor bus, which cannot be reordered)");
			}
			cur.erase (it);
			long idx = std::lround (*index);
			if (idx < 0) {
				idx = 0;
			}
			if (idx > (long)cur.size ()) {
				idx = cur.size ();
			}
			next = cur;
			next.insert (next.begin () + idx, r);
		}

		{
			ARDOUR::PresentationInfo::ChangeSuspender cs;
			ARDOUR::PresentationInfo::order_t         o = 0;
			for (auto const& r : next) {
				r->set_presentation_order (o++);
			}
		}

		std::ostringstream st;
		st << "{\"order\":[";
		for (size_t i = 0; i < next.size (); ++i) {
			st << (i ? "," : "") << "{\"id\":\"" << json_escape (next[i]->id ().to_s ()) << "\",\"name\":\"" << json_escape (next[i]->name ())
			   << "\",\"presentationOrder\":" << next[i]->presentation_info ().order () << "}";
		}
		st << "],\"undoable\":false}";
		return hx_result (id, "Tracks reordered", st.str ());
	});
}

static std::string
hx_track_remove (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string rid = hx_route_id_arg (root);
	std::shared_ptr<ARDOUR::Route> r0 = route_by_mcp_id (session, rid);
	if (rid.empty () || !r0) {
		return jsonrpc_error (id, -32602, rid.empty () ? "Missing track_id" : "Route not found");
	}
	if (r0->is_singleton () || r0->is_auditioner ()) {
		return jsonrpc_error (id, -32602, "The master and monitor buses cannot be removed");
	}
	r0.reset ();
	if (!hx_arg_bool (root, { "confirm" }, false)) {
		return jsonrpc_error (id, -32602, "Removing a track cannot be undone: pass confirm:true (after asking the person), and save a snapshot first if in doubt");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 30000, [sess, rid, id] () -> std::string {
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, rid);
		if (!r) {
			return jsonrpc_error (id, -32602, "Route not found");
		}
		const std::string name = r->name ();
		sess->remove_route (r);
		r.reset ();
		std::ostringstream st;
		st << "{\"id\":\"" << json_escape (rid) << "\",\"name\":\"" << json_escape (name) << "\",\"removed\":"
		   << (route_by_mcp_id (*sess, rid) ? "false" : "true") << ",\"undoable\":false}";
		return hx_result (id, "Track removed", st.str ());
	});
}

/* ---- session/export_mix + export/status -------------------------------- */

struct HxStemItem {
	std::string                    track_id;
	std::string                    track_name;
	std::shared_ptr<ARDOUR::Route> route;
	std::string                    requested_path;
	std::string                    produced_path;
	std::string                    state = "pending"; /* pending, running, done, failed */
	std::string                    error;
	bool                           have_analysis = false;
	float                          peak_db = 0, truepeak_db = 0, lufs = 0, lra = 0;
	bool                           have_loudness = false, have_dbtp = false;
};


struct HxExportJob {
	std::string      id;
	std::string      state; /* running, done, failed */
	std::string      requested_path;
	std::string      produced_path;
	std::string      error;
	samplepos_t      start = 0;
	samplepos_t      end   = 0;
	ARDOUR::Session* session = 0;
	bool             finish_queued = false;
	bool             have_analysis = false;
	float            peak_db = 0, truepeak_db = 0, lufs = 0, lra = 0;
	bool             have_loudness = false, have_dbtp = false;
	std::chrono::steady_clock::time_point started, finished;
	std::shared_ptr<ARDOUR::ExportProfileManager> manager;

	/* Hypnomix stems_export batch state */
	bool                                                          is_stems = false;
	std::string                                                   tap;
	std::string                                                   folder;
	int                                                           bit_depth = 24;
	ARDOUR::ExportFormatBase::SampleRate                          sample_rate = ARDOUR::ExportFormatBase::SR_Session;
	ARDOUR::ExportFormatBase::DitherType                          dither_type = ARDOUR::ExportFormatBase::D_None;
	bool                                                          include_master_chain = true;
	size_t                                                        stem_index = 0;
	std::vector<HxStemItem>                                       stems;
	std::vector<std::pair<std::weak_ptr<ARDOUR::Route>, bool> >   saved_solos;
	std::vector<std::pair<std::weak_ptr<ARDOUR::Processor>, bool> > saved_master_plugins;
	PBD::EventLoop*                                               loop = 0;
};

static bool hx_stems_start_current_stem (ARDOUR::Session& s, const std::shared_ptr<HxExportJob>& job, std::string& err_out);
static void hx_stems_restore_state (ARDOUR::Session& s, HxExportJob& job);

static std::mutex                                          hx_export_mutex;
static std::map<std::string, std::shared_ptr<HxExportJob>> hx_export_jobs;
static std::shared_ptr<HxExportJob>                        hx_export_active;
static unsigned                                            hx_export_counter = 0;

static std::string
hx_export_job_json (const std::shared_ptr<HxExportJob>& job)
{
	/* caller holds hx_export_mutex */
	std::ostringstream ss;
	ss << "{\"jobId\":\"" << json_escape (job->id) << "\",\"state\":\"" << job->state << "\""
	   << ",\"path\":\"" << json_escape (job->is_stems ? job->folder : job->requested_path) << "\""
	   << ",\"startSample\":" << job->start << ",\"endSample\":" << job->end;
	double cur_p = 0;
	if (job->state == "running" && job->session) {
		std::shared_ptr<ARDOUR::ExportStatus> st = job->session->get_export_status ();
		if (st && st->total_samples > 0) {
			cur_p = std::min (1.0, (double)st->processed_samples / (double)st->total_samples);
		}
	}
	if (job->is_stems) {
		size_t done_cnt = 0;
		for (auto const& si : job->stems) {
			if (si.state == "done") {
				++done_cnt;
			}
		}
		double overall = job->stems.empty () ? (job->state == "done" ? 1.0 : 0.0)
		                                     : (job->state == "done" ? 1.0 : std::min (1.0, ((double)done_cnt + (job->state == "running" ? cur_p : 0.0)) / (double)job->stems.size ()));
		ss << ",\"progress\":" << overall;
		ss << ",\"tap\":\"" << json_escape (job->tap) << "\",\"folder\":\"" << json_escape (job->folder) << "\""
		   << ",\"completedStems\":" << done_cnt << ",\"totalStems\":" << job->stems.size ();
		ss << ",\"stems\":[";
		for (size_t i = 0; i < job->stems.size (); ++i) {
			const HxStemItem& si = job->stems[i];
			double sp = (si.state == "done") ? 1.0 : (si.state == "running" ? cur_p : 0.0);
			ss << (i ? "," : "") << "{\"trackId\":\"" << json_escape (si.track_id) << "\""
			   << ",\"trackName\":\"" << json_escape (si.track_name) << "\""
			   << ",\"path\":\"" << json_escape (si.requested_path) << "\""
			   << ",\"state\":\"" << si.state << "\""
			   << ",\"progress\":" << sp;
			if (!si.error.empty ()) {
				ss << ",\"error\":\"" << json_escape (si.error) << "\"";
			}
			if (si.have_analysis) {
				ss << ",\"analysis\":{\"peakDb\":" << hx_db_json (si.peak_db)
				   << ",\"truePeakDb\":" << (si.have_dbtp ? hx_db_json (si.truepeak_db) : std::string ("null"))
				   << ",\"integratedLufs\":" << ((si.have_loudness && si.lufs > -180) ? hx_db_json (si.lufs) : std::string ("null"))
				   << ",\"loudnessRangeLu\":" << (si.have_loudness ? hx_db_json (si.lra) : std::string ("null")) << "}";
			} else {
				ss << ",\"analysis\":null";
			}
			ss << "}";
		}
		ss << "]";
	} else {
		if (job->state == "running" && job->session) {
			ss << ",\"progress\":" << cur_p;
		} else {
			ss << ",\"progress\":" << (job->state == "done" ? 1 : 0);
		}
	}
	const auto until   = (job->state == "running") ? std::chrono::steady_clock::now () : job->finished;
	const double secs  = std::chrono::duration<double> (until - job->started).count ();
	ss << ",\"elapsedSeconds\":" << secs;
	if (!job->error.empty ()) {
		ss << ",\"error\":\"" << json_escape (job->error) << "\"";
	}
	if (job->have_analysis) {
		ss << ",\"analysis\":{\"peakDb\":" << hx_db_json (job->peak_db)
		   << ",\"truePeakDb\":" << (job->have_dbtp ? hx_db_json (job->truepeak_db) : std::string ("null"))
		   << ",\"integratedLufs\":" << ((job->have_loudness && job->lufs > -180) ? hx_db_json (job->lufs) : std::string ("null"))
		   << ",\"loudnessRangeLu\":" << (job->have_loudness ? hx_db_json (job->lra) : std::string ("null")) << "}";
	} else {
		ss << ",\"analysis\":null";
	}
	ss << "}";
	return ss.str ();
}

/* service thread, after every lws_service (): once the engine has finished the
 * bounce, hand the export's finish () to the UI thread (as the export dialog does) */
static void
hx_export_tick (PBD::EventLoop* loop)
{
	std::shared_ptr<HxExportJob> job;
	{
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		job = hx_export_active;
		if (!job || job->finish_queued || !job->session) {
			return;
		}
		std::shared_ptr<ARDOUR::ExportStatus> st = job->session->get_export_status ();
		if (st->running ()) {
			return;
		}
		job->finish_queued = true;
	}

	std::function<void ()> finish = [job] () {
		ARDOUR::Session* sess;
		{
			std::lock_guard<std::mutex> lk (hx_export_mutex);
			sess = job->session; /* null once hx_export_forget () ran: the session may be gone */
		}
		if (!sess) {
			return;
		}
		std::shared_ptr<ARDOUR::ExportStatus> st = sess->get_export_status ();
		st->finish (ARDOUR::TRS_UI);

		if (job->is_stems) {
			bool start_next = false;
			{
				std::lock_guard<std::mutex> lk (hx_export_mutex);
				if (job->stem_index < job->stems.size ()) {
					HxStemItem& si = job->stems[job->stem_index];
					if (!st->result_map.empty ()) {
						ARDOUR::ExportAnalysisPtr a = st->result_map.begin ()->second;
						if (a) {
							si.have_analysis = true;
							si.peak_db       = accurate_coefficient_to_dB (a->peak);
							si.truepeak_db   = accurate_coefficient_to_dB (a->truepeak);
							si.lufs          = a->integrated_loudness;
							si.lra           = a->loudness_range;
							si.have_loudness = a->have_loudness;
							si.have_dbtp     = a->have_dbtp;
						}
					}
					if (st->aborted () || st->errors ()) {
						si.state = "failed";
						si.error = st->errors () ? "The export reported errors (see the session log)" : "The export was aborted";
					} else if (!Glib::file_test (si.produced_path, Glib::FILE_TEST_IS_REGULAR)) {
						si.state = "failed";
						si.error = std::string ("The export finished but the file is missing: ") + si.produced_path;
					} else {
						if (si.produced_path != si.requested_path) {
							if (::g_rename (si.produced_path.c_str (), si.requested_path.c_str ()) != 0) {
								si.state = "failed";
								si.error = std::string ("Exported to ") + si.produced_path + " but could not rename it to the requested path";
							}
						}
						if (si.state != "failed") {
							si.state = "done";
						}
					}
					job->manager.reset ();
					if (si.state == "failed") {
						job->state    = "failed";
						job->error    = si.error;
						job->finished = std::chrono::steady_clock::now ();
					} else if (job->stem_index + 1 < job->stems.size ()) {
						job->stem_index++;
						start_next = true;
					} else {
						job->state    = "done";
						job->finished = std::chrono::steady_clock::now ();
					}
				} else {
					job->manager.reset ();
					job->state    = "done";
					job->finished = std::chrono::steady_clock::now ();
				}
			}
			if (start_next) {
				std::string err;
				if (!hx_stems_start_current_stem (*sess, job, err)) {
					hx_stems_restore_state (*sess, *job);
					std::lock_guard<std::mutex> lk (hx_export_mutex);
					if (job->stem_index < job->stems.size ()) {
						job->stems[job->stem_index].state = "failed";
						job->stems[job->stem_index].error = err;
					}
					job->state    = "failed";
					job->error    = err;
					job->finished = std::chrono::steady_clock::now ();
					job->manager.reset ();
					hx_export_active.reset ();
				} else {
					std::lock_guard<std::mutex> lk (hx_export_mutex);
					job->finish_queued = false;
				}
			} else {
				hx_stems_restore_state (*sess, *job);
				std::lock_guard<std::mutex> lk (hx_export_mutex);
				hx_export_active.reset ();
			}
			return;
		}
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		job->finished = std::chrono::steady_clock::now ();
		if (!st->result_map.empty ()) {
			ARDOUR::ExportAnalysisPtr a = st->result_map.begin ()->second;
			if (a) {
				job->have_analysis = true;
				job->peak_db       = accurate_coefficient_to_dB (a->peak);
				job->truepeak_db   = accurate_coefficient_to_dB (a->truepeak);
				job->lufs          = a->integrated_loudness;
				job->lra           = a->loudness_range;
				job->have_loudness = a->have_loudness;
				job->have_dbtp     = a->have_dbtp;
			}
		}
		if (st->aborted () || st->errors ()) {
			job->state = "failed";
			job->error = st->errors () ? "The export reported errors (see the session log)" : "The export was aborted";
		} else if (!Glib::file_test (job->produced_path, Glib::FILE_TEST_IS_REGULAR)) {
			job->state = "failed";
			job->error = std::string ("The export finished but the file is missing: ") + job->produced_path;
		} else {
			if (job->produced_path != job->requested_path) {
				::g_unlink (job->requested_path.c_str ());
				if (::g_rename (job->produced_path.c_str (), job->requested_path.c_str ()) != 0) {
					job->state = "failed";
					job->error = std::string ("Exported to ") + job->produced_path + " but could not rename it to the requested path";
				}
			}
			if (job->state != "failed") {
				job->state = "done";
			}
		}
		job->manager.reset ();
		hx_export_active.reset ();
	};

	if (!loop || !loop->call_slot (MISSING_INVALIDATOR, finish)) {
		finish ();
	}
}

/* Hypnomix: let the process thread run every change queued before a bounce
 * (track_set_mute, faders, plug-in parameters are queued as realtime events;
 * a playlist change from region_set_warp/clear_warp, undo or redo queues a
 * disk-buffer overwrite that the butler must finish first), and their declick
 * ramps settle, before the export starts. A queued mute otherwise took effect
 * inside the bounce (its first ~50 ms faded out), or, before session_export.cc
 * ran postponed events, not at all. Each fence is a realtime event queued
 * after the previous one ran, so it runs in a later process cycle than
 * everything queued before it (postponed events too: they stay in order).
 * Returns false when the engine did not run them within timeout_ms. */
static bool
hx_settle_queued_changes (ARDOUR::Session& session, PBD::EventLoop* loop, int timeout_ms)
{
	ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
	if (!ae || !ae->running ()) {
		return false;
	}
	const double sr  = std::max (1.0, (double)session.nominal_sample_rate ());
	const double bs  = std::max (16.0, (double)ae->samples_per_cycle ());
	const int    nfc = 2 + (int)std::ceil (0.1 * sr / bs); /* the changes' cycle, then >= 100 ms of audio after them */
	const auto   deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (timeout_ms);
	for (int c = 0; c < nfc; ++c) {
		std::shared_ptr<std::atomic<bool> > ran (new std::atomic<bool> (false));
		ARDOUR::SessionEvent* ev = new ARDOUR::SessionEvent (ARDOUR::SessionEvent::RealTimeOperation, ARDOUR::SessionEvent::Add, ARDOUR::SessionEvent::Immediate, 0, 0.0);
		ev->rt_slot    = [ran] () { ran->store (true); };
		ev->rt_return  = ARDOUR::Session::rt_cleanup;
		ev->event_loop = loop;
		session.queue_event (ev);
		while (!ran->load ()) {
			if (std::chrono::steady_clock::now () > deadline || hx_stopping.load ()) {
				return false;
			}
			std::this_thread::sleep_for (std::chrono::milliseconds (2));
		}
	}
	return true;
}

static std::string
hx_session_export_mix (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string path = hx_arg_string (root, { "path" }).value_or ("");
	if (path.empty () || !Glib::path_is_absolute (path)) {
		return jsonrpc_error (id, -32602, "path must be an absolute file path ending in .wav");
	}
	const std::string format = hx_arg_string (root, { "format" }).value_or ("wav");
	if (format != "wav") {
		return jsonrpc_error (id, -32602, "Only format \"wav\" is supported");
	}
	if (path.size () < 5 || lower_ascii (path.substr (path.size () - 4)) != ".wav") {
		return jsonrpc_error (id, -32602, "path must end in .wav");
	}
	const std::string folder = Glib::path_get_dirname (path);
	if (!Glib::file_test (folder, Glib::FILE_TEST_IS_DIR)) {
		return jsonrpc_error (id, -32602, std::string ("Folder does not exist: ") + folder);
	}

	std::optional<double> s_opt, e_opt, bits_opt, ndb_opt, wait_ms;
	if (!hx_arg_number (root, { "start_samples", "startSamples" }, s_opt) || !hx_arg_number (root, { "end_samples", "endSamples" }, e_opt) || !hx_arg_number (root, { "bit_depth", "bitDepth" }, bits_opt) || !hx_arg_number (root, { "normalize_dbfs", "normalizeDbfs" }, ndb_opt) || !hx_arg_number (root, { "wait_ms", "waitMs" }, wait_ms)) {
		return jsonrpc_error (id, -32602, "start_samples, end_samples, bit_depth, normalize_dbfs and wait_ms must be numbers");
	}
	const int bits = bits_opt ? (int)*bits_opt : 24;
	if (bits != 16 && bits != 24 && bits != 32) {
		return jsonrpc_error (id, -32602, "bit_depth must be 16, 24 or 32 (32 = float)");
	}
	const bool  normalize = hx_arg_bool (root, { "normalize" }, false);
	const float norm_dbfs = ndb_opt ? (float)*ndb_opt : 0.f;
	if (norm_dbfs > 0.f || norm_dbfs < -60.f) {
		return jsonrpc_error (id, -32602, "normalize_dbfs must be between -60 and 0");
	}

	samplepos_t start = 0, end = 0;
	if (s_opt || e_opt) {
		if (!s_opt || !e_opt) {
			return jsonrpc_error (id, -32602, "Give both start_samples and end_samples, or neither (session range)");
		}
		start = (samplepos_t)llround (*s_opt);
		end   = (samplepos_t)llround (*e_opt);
	} else if (ARDOUR::Location* srl = session.locations ()->session_range_location ()) {
		start = srl->start_sample ();
		end   = srl->end_sample ();
	}
	if (start < 0 || end <= start) {
		return jsonrpc_error (id, -32602, "Nothing to export: set start_samples/end_samples (end > start), or give the session a range");
	}

	{
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		if (hx_export_active) {
			return jsonrpc_error (id, -32003, std::string ("An export is already running: ") + hx_export_active->id);
		}
	}

	if (!hx_settle_queued_changes (session, loop, 10000)) {
		PBD::warning << "MCPHttp: session_export_mix: queued changes did not settle within 10 s; exporting anyway" << endmsg;
	}

	ARDOUR::Session* sess   = &session;
	const std::string name  = PBD::basename_nosuffix (path);
	std::string       r = hx_run_on_ui (loop, id, 30000, [sess, id, path, folder, name, start, end, bits, normalize, norm_dbfs] () -> std::string {
		ARDOUR::Session& s = *sess;
		if (s.get_export_status ()->running ()) {
			return jsonrpc_error (id, -32003, "The session is already exporting");
		}
		if (!s.master_out ()) {
			return jsonrpc_error (id, -32000, "The session has no master bus");
		}

		std::shared_ptr<HxExportJob> job (new HxExportJob);
		job->session        = sess;
		job->requested_path = path;
		job->start          = start;
		job->end            = end;
		job->manager.reset (new ARDOUR::ExportProfileManager (s, ARDOUR::ExportProfileManager::RangeExport));

		ARDOUR::ExportProfileManager& mgr = *job->manager;
		ARDOUR::ExportPresetPtr       wav;
		for (auto const& p : mgr.get_presets ()) {
			if (p->id ().to_s () == "75969a1c-3133-4694-864b-a1fa50e43348") { /* share/export/wav.preset */
				wav = p;
			}
		}
		if (!wav) {
			return jsonrpc_error (id, -32000, "The WAV export preset (wav.preset) is not installed");
		}
		mgr.load_preset (wav);

		auto cc = mgr.get_channel_configs ();
		if (cc.empty () || cc.front ()->config->get_n_chans () == 0) {
			return jsonrpc_error (id, -32000, "No master-bus channels to export");
		}

		std::shared_ptr<ARDOUR::ExportHandler> handler = s.get_export_handler ();
		auto ts = mgr.get_timespans ();
		if (ts.empty ()) {
			return jsonrpc_error (id, -32000, "Export setup failed (no timespan state)");
		}
		if (ts.front ()->timespans->empty ()) {
			ts.front ()->timespans->push_back (handler->add_timespan ());
		}
		ARDOUR::ExportTimespanPtr span = ts.front ()->timespans->front ();
		span->set_name (name);
		span->set_realtime (false);
		span->set_range (start, end);

		auto fms = mgr.get_formats ();
		auto fns = mgr.get_filenames ();
		if (fms.empty () || fns.empty ()) {
			return jsonrpc_error (id, -32000, "Export setup failed (no format or filename)");
		}
		for (auto const& fm : fms) {
			std::shared_ptr<ARDOUR::ExportFormatSpecification> f = fm->format;
			f->set_sample_format (bits == 16 ? ARDOUR::ExportFormatBase::SF_16 : bits == 24 ? ARDOUR::ExportFormatBase::SF_24 : ARDOUR::ExportFormatBase::SF_Float);
			f->set_dither_type (bits == 16 ? ARDOUR::ExportFormatBase::D_Shaped : ARDOUR::ExportFormatBase::D_None);
			f->set_normalize (normalize);
			f->set_normalize_loudness (false);
			f->set_normalize_dbfs (norm_dbfs);
			f->set_analyse (true);
			f->set_tag (false);
		}
		for (auto const& fn : fns) {
			fn->filename->set_folder (folder);
			fn->filename->set_timespan (span);
		}
		job->produced_path = fns.front ()->filename->get_path (fms.front ()->format);

		mgr.prepare_for_export ();
		try {
			if (0 != handler->do_export ()) {
				return jsonrpc_error (id, -32000, "The engine refused to start the export (is the audio engine running?)");
			}
		} catch (std::exception& e) {
			return jsonrpc_error (id, -32000, std::string ("Export initialization failed: ") + e.what ());
		}

		std::lock_guard<std::mutex> lk (hx_export_mutex);
		job->id      = string_compose ("export-%1", ++hx_export_counter);
		job->state   = "running";
		job->started = std::chrono::steady_clock::now ();
		hx_export_jobs[job->id] = job;
		hx_export_active        = job;
		return hx_result (id, "Export started", hx_export_job_json (job));
	});

	if (!wait_ms || *wait_ms <= 0 || r.find ("\"error\"") != std::string::npos) {
		return r;
	}

	/* optional blocking: poll until done or the wait runs out */
	std::shared_ptr<HxExportJob> job;
	{
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		job = hx_export_active;
	}
	if (!job) {
		return r;
	}
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds ((long long)std::min (*wait_ms, 600000.0));
	while (std::chrono::steady_clock::now () < deadline && !hx_stopping.load ()) {
		hx_export_tick (loop);
		{
			std::lock_guard<std::mutex> lk (hx_export_mutex);
			if (job->state != "running") {
				return hx_result (id, job->state == "done" ? "Export finished" : "Export failed", hx_export_job_json (job));
			}
		}
		std::this_thread::sleep_for (std::chrono::milliseconds (50));
	}
	std::lock_guard<std::mutex> lk (hx_export_mutex);
	return hx_result (id, "Export still running (poll export_status)", hx_export_job_json (job));
}

static std::string
hx_export_status (const pt::ptree& root, const std::string& id)
{
	const std::string jid = hx_arg_string (root, { "job_id", "jobId" }).value_or ("");
	std::lock_guard<std::mutex> lk (hx_export_mutex);
	if (jid.empty ()) {
		std::ostringstream st;
		st << "{\"jobs\":[";
		bool first = true;
		for (auto const& j : hx_export_jobs) {
			st << (first ? "" : ",") << hx_export_job_json (j.second);
			first = false;
		}
		st << "]}";
		return hx_result (id, "Export jobs", st.str ());
	}
	auto it = hx_export_jobs.find (jid);
	if (it == hx_export_jobs.end ()) {
		return jsonrpc_error (id, -32602, "Unknown job_id");
	}
	return hx_result (id, std::string ("Export ") + it->second->state, hx_export_job_json (it->second));
}

/* ---- session/list_snapshots ------------------------------------------- */

static std::string
hx_session_list_snapshots (ARDOUR::Session& session, const std::string& id)
{
	std::vector<std::string> snaps;
	try {
		Glib::Dir dir (session.path ());
		for (Glib::DirIterator i = dir.begin (); i != dir.end (); ++i) {
			const std::string f = *i;
			const std::string suffix (ARDOUR::statefile_suffix);
			if (f.size () > suffix.size () && f.compare (f.size () - suffix.size (), suffix.size (), suffix) == 0 && f[0] != '.') {
				snaps.push_back (f.substr (0, f.size () - suffix.size ()));
			}
		}
	} catch (Glib::Error const& e) {
		return jsonrpc_error (id, -32000, std::string ("Cannot read the session folder: ") + e.what ());
	}
	std::sort (snaps.begin (), snaps.end ());

	std::ostringstream st;
	st << "{\"sessionName\":\"" << json_escape (session.name ()) << "\",\"current\":\"" << json_escape (session.snap_name ()) << "\""
	   << ",\"folder\":\"" << json_escape (session.path ()) << "\",\"dirty\":" << (session.dirty () ? "true" : "false") << ",\"snapshots\":[";
	for (size_t i = 0; i < snaps.size (); ++i) {
		const std::string file = Glib::build_filename (session.path (), snaps[i] + ARDOUR::statefile_suffix);
		GStatBuf          sb;
		long long         mtime = 0;
		if (g_stat (file.c_str (), &sb) == 0) {
			mtime = (long long)sb.st_mtime;
		}
		st << (i ? "," : "") << "{\"name\":\"" << json_escape (snaps[i]) << "\",\"file\":\"" << json_escape (file) << "\""
		   << ",\"current\":" << (snaps[i] == session.snap_name () ? "true" : "false") << ",\"modified\":" << mtime << "}";
	}
	st << "]}";
	return hx_result (id, string_compose ("%1 snapshot(s)", snaps.size ()), st.str ());
}

/* MCPHttpServer::stop (), after the service thread has gone: the session this
 * server belongs to is closing, so no job may touch it again (the job tables are
 * static and outlive the server) */
static void
hx_export_forget ()
{
	std::lock_guard<std::mutex> lk (hx_export_mutex);
	for (auto& j : hx_export_jobs) {
		if (j.second->state == "running") {
			j.second->state    = "failed";
			j.second->error    = "The MCP server stopped (session closed?) before the export finished";
			j.second->finished = std::chrono::steady_clock::now ();
		}
		j.second->session = 0;
		j.second->manager.reset ();
		for (auto& si : j.second->stems) {
			si.route.reset ();
		}
		j.second->stems.clear ();
		j.second->saved_solos.clear ();
		j.second->saved_master_plugins.clear ();
	}
	hx_export_jobs.clear ();
	hx_export_active.reset ();
}

/* ---- region/get_warp, region/set_warp, region/clear_warp (Hypnomix warp maps, phase A) ---- */

static std::string
hx_source_json (const std::shared_ptr<ARDOUR::Source>& src)
{
	std::shared_ptr<ARDOUR::FileSource> fs = std::dynamic_pointer_cast<ARDOUR::FileSource> (src);
	std::ostringstream ss;
	ss << "{\"id\":\"" << json_escape (src->id ().to_s ()) << "\",\"name\":\"" << json_escape (src->name ()) << "\""
	   << ",\"path\":\"" << json_escape (fs ? fs->path () : std::string ()) << "\"}";
	return ss.str ();
}

static std::string
hx_warp_json (const std::shared_ptr<ARDOUR::AudioRegion>& ar)
{
	const double      sr    = ar->session ().sample_rate ();
	const samplepos_t pos   = ar->position_sample ();
	const samplepos_t start = ar->start_sample ();
	std::ostringstream ss;
	ss << std::setprecision (12);
	ss << "{\"regionId\":\"" << json_escape (ar->id ().to_s ()) << "\""
	   << ",\"warped\":" << (ar->has_warp_map () ? "true" : "false")
	   << ",\"sampleRate\":" << (long long)sr
	   << ",\"positionSamples\":" << pos << ",\"startSamples\":" << start << ",\"lengthSamples\":" << ar->length_samples ()
	   << ",\"anchors\":[";
	std::vector<ARDOUR::WarpAnchor> const& an = ar->warp_map ().anchors ();
	for (size_t i = 0; i < an.size (); ++i) {
		const samplepos_t tl = pos + (an[i].natural - start);
		ss << (i ? "," : "") << "{\"source_time\":" << an[i].source / sr << ",\"timeline_time\":" << tl / sr
		   << ",\"source_sample\":" << an[i].source << ",\"timeline_sample\":" << tl << "}";
	}
	ss << "],\"playingSources\":[";
	for (uint32_t c = 0; c < ar->n_channels (); ++c) {
		ss << (c ? "," : "") << hx_source_json (ar->source (c));
	}
	ss << "],\"originalSources\":[";
	std::vector<std::shared_ptr<ARDOUR::AudioSource> > orig;
	std::string                                         err;
	if (ARDOUR::RegionWarp::original_sources (ar, orig, err)) {
		for (size_t c = 0; c < orig.size (); ++c) {
			ss << (c ? "," : "") << hx_source_json (orig[c]);
		}
	}
	ss << "]}";
	return ss.str ();
}

static std::string
hx_region_get_warp (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string err;
	if (!hx_audio_region (root, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	pt::ptree args = root;
	return hx_run_on_ui (loop, id, 10000, [args, id] () -> std::string {
		std::string err;
		std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (args, err);
		if (!ar) {
			return jsonrpc_error (id, -32602, err);
		}
		return hx_result (id, ar->has_warp_map () ? string_compose ("%1 warp anchor(s)", ar->warp_map ().anchors ().size ()) : std::string ("Region is not warped"), hx_warp_json (ar));
	});
}

struct HxAnchorArg {
	bool   samples; /* true: source_sample/timeline_sample, false: seconds */
	double source;
	double timeline;
};

static std::string
hx_region_set_warp (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string err;
	if (!hx_audio_region (root, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	const pt::ptree* pn = hx_arg_node (root, { "anchors", "markers" });
	if (!pn || (pn->empty () && !pn->data ().empty ())) { /* missing, or a scalar instead of an array (would clear the map) */
		return jsonrpc_error (id, -32602, "Missing anchors ([{source_time, timeline_time}, ...] in seconds; [] or region_clear_warp removes the map)");
	}
	std::vector<HxAnchorArg> in;
	for (pt::ptree::const_iterator i = pn->begin (); i != pn->end (); ++i) {
		auto num = [&] (const char* k, double& out) -> bool {
			boost::optional<const pt::ptree&> c = i->second.get_child_optional (k);
			if (!c || !c->empty ()) {
				return false;
			}
			char* end = 0;
			out       = std::strtod (c->data ().c_str (), &end);
			return end && *end == '\0' && std::isfinite (out);
		};
		HxAnchorArg a;
		if (num ("source_sample", a.source) && num ("timeline_sample", a.timeline)) {
			a.samples = true;
		} else if (num ("source_time", a.source) && num ("timeline_time", a.timeline)) {
			a.samples = false;
		} else {
			return jsonrpc_error (id, -32602, "Each anchor must be {source_time, timeline_time} (seconds) or {source_sample, timeline_sample}");
		}
		/* keep the sample conversion (llround to int64) and natural = start + (tl - pos) far from overflow */
		const double lim = a.samples ? 1e12 : 1e7;
		if (std::fabs (a.source) > lim || std::fabs (a.timeline) > lim) {
			return jsonrpc_error (id, -32602, "Anchor time out of range");
		}
		in.push_back (a);
	}

	ARDOUR::Session* sess = &session;
	pt::ptree        args = root;
	return hx_run_on_ui (loop, id, 300000, [sess, args, id, in] () -> std::string {
		std::string err;
		std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (args, err);
		if (!ar) {
			return jsonrpc_error (id, -32602, err);
		}
		const double      sr    = sess->sample_rate ();
		const samplepos_t pos   = ar->position_sample ();
		const samplepos_t start = ar->start_sample ();
		std::vector<ARDOUR::WarpAnchor> an;
		for (auto const& a : in) {
			const double src = a.samples ? a.source : a.source * sr;
			const double tl  = a.samples ? a.timeline : a.timeline * sr;
			an.push_back (ARDOUR::WarpAnchor (start + ((samplepos_t)llround (tl) - pos), (samplepos_t)llround (src)));
		}
		std::sort (an.begin (), an.end (), [] (ARDOUR::WarpAnchor const& x, ARDOUR::WarpAnchor const& y) { return x.natural < y.natural; });
		if (an.empty () && !ar->has_warp_map ()) {
			return hx_result (id, "Region is not warped", hx_warp_json (ar));
		}
		const std::string old_id = ar->id ().to_s ();
		std::shared_ptr<ARDOUR::AudioRegion> nr = ARDOUR::RegionWarp::apply (ar, an, err);
		if (!nr) {
			return jsonrpc_error (id, -32602, std::string ("Warp not applied: ") + err);
		}
		std::string js = hx_warp_json (nr);
		js             = std::string ("{\"previousRegionId\":\"") + json_escape (old_id) + "\"," + js.substr (1);
		return hx_result (id, an.empty () ? "Warp map removed: the region plays its original audio" : string_compose ("Region warped with %1 anchor(s) (new region id %2)", an.size (), nr->id ().to_s ()), js);
	});
}

static std::string
hx_region_clear_warp (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string err;
	if (!hx_audio_region (root, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	pt::ptree args = root;
	return hx_run_on_ui (loop, id, 60000, [args, id] () -> std::string {
		std::string err;
		std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (args, err);
		if (!ar) {
			return jsonrpc_error (id, -32602, err);
		}
		if (!ar->has_warp_map ()) {
			return hx_result (id, "Region is not warped", hx_warp_json (ar));
		}
		const std::string old_id = ar->id ().to_s ();
		std::shared_ptr<ARDOUR::AudioRegion> nr = ARDOUR::RegionWarp::clear (ar, err);
		if (!nr) {
			return jsonrpc_error (id, -32602, std::string ("Warp not cleared: ") + err);
		}
		std::string js = hx_warp_json (nr);
		js             = std::string ("{\"previousRegionId\":\"") + json_escape (old_id) + "\"," + js.substr (1);
		return hx_result (id, "Warp map removed: the region plays its original audio", js);
	});
}

/* ==== Hypnomix takes and comping: playlist_list, playlist_new, playlist_select, take_list, comp_range ====
 * (ardour/take_comp.h; kept in one block so merges with other Hypnomix tool blocks stay easy) */

static std::shared_ptr<ARDOUR::Track>
hx_takes_track (ARDOUR::Session& session, const pt::ptree& root, std::string& err)
{
	const std::string rid = hx_route_id_arg (root);
	if (rid.empty ()) {
		err = "Missing track_id";
		return std::shared_ptr<ARDOUR::Track> ();
	}
	std::shared_ptr<ARDOUR::Track> tr = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (session, rid));
	if (!tr) {
		err = "Track not found (track_id must be a track's route id from tracks_list)";
		return tr;
	}
	if (tr->data_type () != ARDOUR::DataType::AUDIO && tr->data_type () != ARDOUR::DataType::MIDI) {
		err = "Takes work on audio or MIDI tracks";
		return std::shared_ptr<ARDOUR::Track> ();
	}
	return tr;
}

static std::shared_ptr<ARDOUR::Playlist>
hx_takes_playlist_of (ARDOUR::Session& session, const std::shared_ptr<ARDOUR::Track>& tr, const std::string& pid)
{
	for (auto const& p : ARDOUR::TakeComp::playlists_for_track (session, tr)) {
		if (p->id ().to_s () == pid) {
			return p;
		}
	}
	return std::shared_ptr<ARDOUR::Playlist> ();
}

static std::string
hx_takes_regions_json (const std::shared_ptr<ARDOUR::Playlist>& pl)
{
	ARDOUR::RegionList rl = pl->region_list_property ().rlist ();
	rl.sort ([] (std::shared_ptr<ARDOUR::Region> const& a, std::shared_ptr<ARDOUR::Region> const& b) { return a->position_sample () < b->position_sample (); });
	std::ostringstream ss;
	ss << "[";
	bool first = true;
	for (auto const& r : rl) {
		std::shared_ptr<ARDOUR::AudioRegion> ar = std::dynamic_pointer_cast<ARDOUR::AudioRegion> (r);
		ss << (first ? "" : ",") << "{\"id\":\"" << json_escape (r->id ().to_s ()) << "\",\"name\":\"" << json_escape (r->name ()) << "\""
		   << ",\"positionSamples\":" << r->position_sample () << ",\"lengthSamples\":" << r->length_samples ()
		   << ",\"startSamples\":" << r->start_sample () << ",\"layer\":" << r->layer ()
		   << ",\"muted\":" << (r->muted () ? "true" : "false");
		if (ar) {
			ss << ",\"gainDb\":" << hx_db_json (accurate_coefficient_to_dB (ar->scale_amplitude ()))
			   << ",\"fadeInSamples\":" << ar->fade_in_length ().samples () << ",\"fadeOutSamples\":" << ar->fade_out_length ().samples ()
			   << ",\"sourceName\":\"" << json_escape (ar->source (0) ? ar->source (0)->name () : std::string ()) << "\"";
		}
		ss << "}";
		first = false;
	}
	ss << "]";
	return ss.str ();
}

static std::string
hx_takes_playlist_json (const std::shared_ptr<ARDOUR::Track>& tr, const std::shared_ptr<ARDOUR::Playlist>& p, bool with_regions)
{
	int        n       = 0;
	const bool is_take = ARDOUR::TakeComp::is_take (p, &n);
	samplepos_t lo = 0, hi = 0;
	bool        any = false;
	for (auto const& r : p->region_list_property ().rlist ()) {
		const samplepos_t a = r->position_sample (), b = a + r->length_samples ();
		lo  = any ? std::min (lo, a) : a;
		hi  = any ? std::max (hi, b) : b;
		any = true;
	}
	std::ostringstream ss;
	ss << "{\"id\":\"" << json_escape (p->id ().to_s ()) << "\",\"name\":\"" << json_escape (p->name ()) << "\""
	   << ",\"active\":" << (tr->playlist () == p ? "true" : "false") << ",\"isTake\":" << (is_take ? "true" : "false")
	   << ",\"take\":";
	if (is_take) {
		ss << n;
	} else {
		ss << "null";
	}
	ss << ",\"regionCount\":" << p->n_regions ();
	if (any) {
		ss << ",\"startSamples\":" << lo << ",\"endSamples\":" << hi;
	} else {
		ss << ",\"startSamples\":null,\"endSamples\":null";
	}
	if (with_regions) {
		ss << ",\"regions\":" << hx_takes_regions_json (p);
	}
	ss << "}";
	return ss.str ();
}

static std::string
hx_playlist_list (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	ARDOUR::Session* sess = &session;
	pt::ptree        args = root;
	return hx_run_on_ui (loop, id, 10000, [sess, args, id] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Track> tr = hx_takes_track (*sess, args, err);
		if (!tr) {
			return jsonrpc_error (id, -32602, err);
		}
		const bool regions = hx_arg_bool (args, { "include_regions", "includeRegions" }, false);
		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (tr->id ().to_s ()) << "\",\"trackName\":\"" << json_escape (tr->name ()) << "\""
		   << ",\"activePlaylistId\":\"" << json_escape (tr->playlist () ? tr->playlist ()->id ().to_s () : std::string ()) << "\",\"playlists\":[";
		bool first = true;
		size_t count = 0;
		for (auto const& p : ARDOUR::TakeComp::playlists_for_track (*sess, tr)) {
			ss << (first ? "" : ",") << hx_takes_playlist_json (tr, p, regions);
			first = false;
			++count;
		}
		ss << "]}";
		return hx_result (id, string_compose ("%1 playlist(s) on %2", count, tr->name ()), ss.str ());
	});
}

static std::string
hx_playlist_new (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::optional<std::string> name = hx_arg_string (root, { "name" });
	if (name && (name->empty () || name->size () > 200)) {
		return jsonrpc_error (id, -32602, "name must be 1..200 characters");
	}
	const bool select = hx_arg_bool (root, { "select" }, false);
	const bool copy   = hx_arg_bool (root, { "copy_active", "copyActive" }, false);
	ARDOUR::Session* sess = &session;
	pt::ptree        args = root;
	return hx_run_on_ui (loop, id, 10000, [sess, args, id, name, select, copy] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Track> tr = hx_takes_track (*sess, args, err);
		if (!tr) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::Playlist> pl;
		if (name) {
			if (sess->playlists ()->by_name (*name)) {
				return jsonrpc_error (id, -32602, "A playlist with that name already exists");
			}
			pl = copy && tr->playlist () ? ARDOUR::PlaylistFactory::create (tr->playlist (), *name, false)
			                             : ARDOUR::PlaylistFactory::create (tr->data_type (), *sess, *name, false);
			if (pl) {
				pl->set_orig_track_id (tr->id ());
				tr->PlaylistAdded (); /* EMIT SIGNAL */
			}
		} else {
			pl = ARDOUR::TakeComp::new_take (*sess, tr, err);
			if (pl && copy && tr->playlist ()) {
				/* a take that starts as a copy of what the track plays now */
				std::shared_ptr<ARDOUR::Playlist> src = tr->playlist ();
				pl->freeze ();
				for (auto const& r : src->region_list_property ().rlist ()) {
					pl->add_region (ARDOUR::RegionFactory::create (r, true), r->position (), 1, false);
				}
				pl->thaw ();
			}
		}
		if (!pl) {
			return jsonrpc_error (id, -32000, err.empty () ? std::string ("Could not create the playlist") : err);
		}
		if (select && tr->use_playlist (tr->data_type (), pl) != 0) {
			return jsonrpc_error (id, -32000, "Playlist created but could not be selected");
		}
		return hx_result (id, string_compose ("Playlist \"%1\" created%2", pl->name (), select ? " and selected" : ""), hx_takes_playlist_json (tr, pl, false));
	});
}

static std::string
hx_playlist_select (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::optional<std::string> pid  = hx_arg_string (root, { "playlist_id", "playlistId" });
	std::optional<std::string> name = hx_arg_string (root, { "name" });
	if ((!pid || pid->empty ()) && (!name || name->empty ())) {
		return jsonrpc_error (id, -32602, "Pass playlist_id or name");
	}
	ARDOUR::Session* sess = &session;
	pt::ptree        args = root;
	return hx_run_on_ui (loop, id, 10000, [sess, args, id, pid, name] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Track> tr = hx_takes_track (*sess, args, err);
		if (!tr) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::Playlist> pl;
		for (auto const& p : ARDOUR::TakeComp::playlists_for_track (*sess, tr)) {
			if ((pid && !pid->empty () && p->id ().to_s () == *pid) || ((!pid || pid->empty ()) && name && p->name () == *name)) {
				pl = p;
				break;
			}
		}
		if (!pl) {
			return jsonrpc_error (id, -32602, "No such playlist on this track (see playlist_list)");
		}
		if (tr->playlist () != pl) {
			if (sess->actively_recording ()) {
				return jsonrpc_error (id, -32000, "Cannot switch playlists while recording");
			}
			if (tr->use_playlist (tr->data_type (), pl) != 0) {
				return jsonrpc_error (id, -32000, "Could not select the playlist");
			}
		}
		return hx_result (id, string_compose ("%1 now plays \"%2\"", tr->name (), pl->name ()), hx_takes_playlist_json (tr, pl, false));
	});
}

static std::string
hx_take_list (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	ARDOUR::Session* sess = &session;
	pt::ptree        args = root;
	return hx_run_on_ui (loop, id, 10000, [sess, args, id] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Track> tr = hx_takes_track (*sess, args, err);
		if (!tr) {
			return jsonrpc_error (id, -32602, err);
		}
		const bool regions = hx_arg_bool (args, { "include_regions", "includeRegions" }, true);
		std::shared_ptr<ARDOUR::Playlist> active = tr->playlist ();
		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (tr->id ().to_s ()) << "\",\"trackName\":\"" << json_escape (tr->name ()) << "\""
		   << ",\"sampleRate\":" << (long long)sess->sample_rate () << ",\"comp\":";
		if (active && !ARDOUR::TakeComp::is_take (active)) {
			ss << hx_takes_playlist_json (tr, active, regions);
		} else {
			ss << "null";
		}
		ss << ",\"auditioning\":" << (active && ARDOUR::TakeComp::is_take (active) ? "true" : "false")
		   << ",\"recordTakes\":" << (sess->config.get_hx_record_takes () ? "true" : "false") << ",\"takes\":[";
		std::vector<std::shared_ptr<ARDOUR::Playlist> > takes = ARDOUR::TakeComp::takes_for_track (*sess, tr);
		for (size_t i = 0; i < takes.size (); ++i) {
			ss << (i ? "," : "") << hx_takes_playlist_json (tr, takes[i], regions);
		}
		ss << "]}";
		return hx_result (id, string_compose ("%1 take(s) on %2", takes.size (), tr->name ()), ss.str ());
	});
}

static std::string
hx_comp_range (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::optional<double> ss_, es_, st_, et_, xf_, take_n;
	if (!hx_arg_number (root, { "start_sample", "startSample" }, ss_) || !hx_arg_number (root, { "end_sample", "endSample" }, es_)
	    || !hx_arg_number (root, { "start" }, st_) || !hx_arg_number (root, { "end" }, et_)
	    || !hx_arg_number (root, { "xfade_ms", "xfadeMs" }, xf_) || !hx_arg_number (root, { "take" }, take_n)) {
		return jsonrpc_error (id, -32602, "start_sample, end_sample, start, end, xfade_ms and take must be numbers");
	}
	const bool by_samples = ss_ || es_;
	const bool by_seconds = st_ || et_;
	if (by_samples == by_seconds || (by_samples && (!ss_ || !es_)) || (by_seconds && (!st_ || !et_))) {
		return jsonrpc_error (id, -32602, "Give the range as start_sample + end_sample, or as start + end in seconds (not both)");
	}
	const double lo = by_samples ? *ss_ : *st_;
	const double hi = by_samples ? *es_ : *et_;
	if (lo < 0 || hi <= lo || hi > (by_samples ? 1e12 : 1e7)) {
		return jsonrpc_error (id, -32602, "Need 0 <= start < end");
	}
	const double xfade_ms = xf_ ? *xf_ : 10.0;
	if (xfade_ms < 0 || xfade_ms > 500) {
		return jsonrpc_error (id, -32602, "xfade_ms must be 0 .. 500");
	}
	std::optional<std::string> take_pid = hx_arg_string (root, { "take_playlist_id", "takePlaylistId" });
	std::optional<std::string> comp_pid = hx_arg_string (root, { "comp_playlist_id", "compPlaylistId" });
	if (take_n && (*take_n < 1 || *take_n != std::floor (*take_n) || *take_n > 1e6)) {
		return jsonrpc_error (id, -32602, "take must be a take number >= 1 (see take_list)");
	}
	if ((!take_pid || take_pid->empty ()) == !take_n) {
		return jsonrpc_error (id, -32602, "Pass take (the take number) or take_playlist_id (one of them)");
	}
	ARDOUR::FadeShape shape = ARDOUR::FadeLinear;
	std::optional<std::string> shape_s = hx_arg_string (root, { "shape" });
	if (shape_s && !hx_fade_shape (*shape_s, shape)) {
		return jsonrpc_error (id, -32602, "shape must be one of linear, fast, slow, constant_power, symmetric");
	}

	ARDOUR::Session* sess = &session;
	pt::ptree        args = root;
	return hx_run_on_ui (loop, id, 30000, [sess, args, id, by_samples, lo, hi, xfade_ms, take_pid, comp_pid, take_n, shape] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Track> tr = hx_takes_track (*sess, args, err);
		if (!tr) {
			return jsonrpc_error (id, -32602, err);
		}
		if (sess->actively_recording ()) {
			return jsonrpc_error (id, -32000, "Cannot comp while recording");
		}
		std::shared_ptr<ARDOUR::Playlist> take;
		if (take_n) {
			for (auto const& p : ARDOUR::TakeComp::takes_for_track (*sess, tr)) {
				int n = 0;
				if (ARDOUR::TakeComp::is_take (p, &n) && n == (int)*take_n) {
					take = p;
					break;
				}
			}
		} else {
			take = hx_takes_playlist_of (*sess, tr, *take_pid);
		}
		if (!take) {
			return jsonrpc_error (id, -32602, "No such take on this track (see take_list)");
		}
		std::shared_ptr<ARDOUR::Playlist> comp = tr->playlist ();
		if (comp_pid && !comp_pid->empty ()) {
			comp = hx_takes_playlist_of (*sess, tr, *comp_pid);
			if (!comp) {
				return jsonrpc_error (id, -32602, "No such comp playlist on this track");
			}
		}
		const double      sr = sess->sample_rate ();
		const samplepos_t s  = by_samples ? (samplepos_t)llround (lo) : (samplepos_t)llround (lo * sr);
		const samplepos_t e  = by_samples ? (samplepos_t)llround (hi) : (samplepos_t)llround (hi * sr);
		const samplecnt_t x  = (samplecnt_t)llround (xfade_ms * sr / 1000.0);

		ARDOUR::TakeComp::CompResult res;
		if (!ARDOUR::TakeComp::comp_range (*sess, tr, take, comp, s, e, x, shape, res, err)) {
			return jsonrpc_error (id, -32602, std::string ("Not comped: ") + err);
		}
		std::ostringstream st;
		st << "{\"trackId\":\"" << json_escape (tr->id ().to_s ()) << "\",\"compPlaylistId\":\"" << json_escape (comp->id ().to_s ()) << "\""
		   << ",\"takePlaylistId\":\"" << json_escape (take->id ().to_s ()) << "\",\"takeName\":\"" << json_escape (take->name ()) << "\""
		   << ",\"startSample\":" << res.start << ",\"endSample\":" << res.end << ",\"xfadeSamples\":" << res.xfade
		   << ",\"joins\":[{\"centerSample\":" << res.start << ",\"fromSample\":" << std::max<samplepos_t> (0, res.start - res.xfade / 2)
		   << ",\"toSample\":" << res.start + res.xfade / 2 << "},{\"centerSample\":" << res.end << ",\"fromSample\":" << res.end - res.xfade / 2
		   << ",\"toSample\":" << res.end + res.xfade / 2 << "}],\"addedRegionIds\":[";
		for (size_t i = 0; i < res.added.size (); ++i) {
			st << (i ? "," : "") << "\"" << json_escape (res.added[i]->id ().to_s ()) << "\"";
		}
		st << "],\"removedRegionIds\":" << json_string_array (res.removed) << ",\"trimmedRegionIds\":" << json_string_array (res.trimmed)
		   << ",\"undoable\":true}";
		return hx_result (id, string_compose ("Comped %1 region(s) from \"%2\" onto \"%3\" (one undo step)", res.added.size (), take->name (), comp->name ()), st.str ());
	});
}

static bool
dispatch_hypnomix_takes_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "playlist_list" || tool_name == "playlist/list") {
		response = hx_playlist_list (session, loop, root, id);
	} else if (tool_name == "playlist_new" || tool_name == "playlist/new") {
		response = hx_playlist_new (session, loop, root, id);
	} else if (tool_name == "playlist_select" || tool_name == "playlist/select") {
		response = hx_playlist_select (session, loop, root, id);
	} else if (tool_name == "take_list" || tool_name == "take/list") {
		response = hx_take_list (session, loop, root, id);
	} else if (tool_name == "comp_range" || tool_name == "comp/range") {
		response = hx_comp_range (session, loop, root, id);
	} else {
		return false;
	}
	return true;
}

/* ==== end of Hypnomix takes and comping ==== */

/* ========================================================================
 * Hypnomix: sidechains and group tracks (LIVE_GAPS.md step 7)
 *
 *   plugin/set_sidechain  feed a plug-in's sidechain input from another track (a pre- or post-fader send
 *                         marked as a sidechain send, the way the GTK pin dialog makes one), or from nothing
 *   plugin/get_sidechain  read the feeds back: one plug-in, one track's plug-ins, or every sidechain in the session
 *   group/create          a "group track" as Live has it: a RouteGroup plus its subgroup bus, made together;
 *                         the members' outputs go to the bus, gain / mute / solo shared only as asked
 *   group/add, group/remove, group/delete, group/set, group/list
 *
 * None of this is in Ardour's undo history (routing, route groups and processors are not): every reply
 * says undoable:false and how to put it back (the opposite call). Everything runs on the UI event loop.
 * ======================================================================== */

static std::string
hxg_jstr (const std::string& s)
{
	return std::string ("\"") + json_escape (s) + "\"";
}

static std::vector<std::string>
hxg_arg_strings (const pt::ptree& root, std::initializer_list<const char*> keys)
{
	std::vector<std::string> out;
	const pt::ptree*         n = hx_arg_node (root, keys);
	if (!n) {
		return out;
	}
	if (n->empty ()) {
		if (!n->data ().empty ()) {
			out.push_back (n->data ());
		}
		return out;
	}
	for (pt::ptree::const_iterator i = n->begin (); i != n->end (); ++i) {
		out.push_back (i->second.data ());
	}
	return out;
}

/* a tri-state bool: unset, true or false (strings "true"/"false"/"1"/"0") */
static bool
hxg_arg_tribool (const pt::ptree& root, std::initializer_list<const char*> keys, std::optional<bool>& out)
{
	out = std::nullopt;
	std::optional<std::string> s = hx_arg_string (root, keys);
	if (!s) {
		return hx_arg_node (root, keys) == 0;
	}
	if (*s == "true" || *s == "1") {
		out = true;
	} else if (*s == "false" || *s == "0") {
		out = false;
	} else if (!s->empty () && *s != "null") {
		return false;
	}
	return true;
}

/* ---- sidechains --------------------------------------------------------- */

struct HxgFeed {
	std::shared_ptr<ARDOUR::Route>     route;
	std::shared_ptr<ARDOUR::Processor> send; /* null for a direct output connection */
	bool                               post_fader = false;
};

static bool
hxg_after_amp (const std::shared_ptr<ARDOUR::Route>& r, const std::shared_ptr<ARDOUR::Processor>& p)
{
	bool seen_amp = false, after = false;
	std::shared_ptr<ARDOUR::Processor> amp = r->amp ();
	r->foreach_processor ([&] (std::weak_ptr<ARDOUR::Processor> wp) {
		std::shared_ptr<ARDOUR::Processor> q = wp.lock ();
		if (q == amp) {
			seen_amp = true;
		}
		if (q == p) {
			after = seen_amp;
		}
	});
	return after;
}

static std::vector<HxgFeed>
hxg_feeds (ARDOUR::Session& s, const std::shared_ptr<ARDOUR::PluginInsert>& pi)
{
	std::vector<HxgFeed>        out;
	std::shared_ptr<ARDOUR::IO> io = pi->sidechain_input ();
	if (!io) {
		return out;
	}
	std::shared_ptr<ARDOUR::RouteList const> rl = s.get_routes ();
	for (auto const& r : *rl) {
		if (r->is_auditioner ()) {
			continue;
		}
		std::shared_ptr<ARDOUR::Processor> proc;
		for (uint32_t n = 0; (proc = r->nth_send (n)); ++n) {
			std::shared_ptr<ARDOUR::IOProcessor> iop = std::dynamic_pointer_cast<ARDOUR::IOProcessor> (proc);
			if (iop && iop->output () && iop->output ()->connected_to (std::shared_ptr<const ARDOUR::IO> (io))) {
				HxgFeed f;
				f.route      = r;
				f.send       = proc;
				f.post_fader = hxg_after_amp (r, proc);
				out.push_back (f);
			}
		}
		if (r->output () && r->output ()->connected_to (std::shared_ptr<const ARDOUR::IO> (io))) {
			HxgFeed f;
			f.route      = r;
			f.post_fader = true;
			out.push_back (f);
		}
	}
	return out;
}

/* does `from` reach `to` through the routing as it is now (outputs, sends, sidechain inputs)? Route::feeds ()
 * reads the session's route graph, which is only resorted later (from the backend), so a connection made a
 * moment ago is not in it yet (checker fix: group_add made a bus loop that way) */
static bool
hxg_reaches (ARDOUR::Session& s, const std::shared_ptr<ARDOUR::Route>& from, const std::shared_ptr<ARDOUR::Route>& to)
{
	if (!from || !to) {
		return false;
	}
	if (from->feeds (to)) {
		return true;
	}
	std::shared_ptr<ARDOUR::RouteList const> rl = s.get_routes ();
	std::vector<std::shared_ptr<ARDOUR::Route>> todo (1, from);
	std::set<ARDOUR::Route*>                    seen;
	seen.insert (from.get ());
	while (!todo.empty ()) {
		std::shared_ptr<ARDOUR::Route> a = todo.back ();
		todo.pop_back ();
		for (auto const& b : *rl) {
			if (b == a || seen.count (b.get ()) || b->is_auditioner ()) {
				continue;
			}
			if (a->direct_feeds_according_to_reality (b)) {
				if (b == to) {
					return true;
				}
				seen.insert (b.get ());
				todo.push_back (b);
			}
		}
	}
	return false;
}

/* the plug-in's own "use the sidechain" switch (ACE Compressor/Expander: "Sidechain"), if it has one */
static bool
hxg_sidechain_switch (const std::shared_ptr<ARDOUR::PluginInsert>& pi, uint32_t& ppi_out, uint32_t& cid_out, std::string& label)
{
	std::shared_ptr<ARDOUR::Plugin> pip = pi->plugin ();
	if (!pip) {
		return false;
	}
	bool ok = false;
	for (uint32_t ppi = 0; ppi < pip->parameter_count (); ++ppi) {
		const uint32_t cid = pip->nth_parameter (ppi, ok);
		if (!ok || !pip->parameter_is_input (cid) || !pip->parameter_is_control (cid)) {
			continue;
		}
		ARDOUR::ParameterDescriptor pd;
		if (pip->get_parameter_descriptor (cid, pd) != 0 || !pd.toggled) {
			continue;
		}
		std::string l = pd.label;
		std::transform (l.begin (), l.end (), l.begin (), [] (unsigned char c) { return std::tolower (c); });
		if (l.find ("sidechain") != std::string::npos || l.find ("side chain") != std::string::npos || l == "sc" || l.find ("key input") != std::string::npos) {
			ppi_out = ppi;
			cid_out = cid;
			label   = pd.label;
			return true;
		}
	}
	return false;
}

static std::string
hxg_sidechain_json (ARDOUR::Session& s, const std::shared_ptr<ARDOUR::Route>& route, uint32_t index, const std::shared_ptr<ARDOUR::PluginInsert>& pi)
{
	std::ostringstream st;
	const ARDOUR::ChanCount pins = pi->sidechain_input_pins ();
	std::shared_ptr<ARDOUR::IO> io = pi->sidechain_input ();
	st << "{\"trackId\":" << hxg_jstr (route->id ().to_s ()) << ",\"trackName\":" << hxg_jstr (route->name ())
	   << ",\"pluginIndex\":" << index << ",\"pluginName\":" << hxg_jstr (pi->name ())
	   << ",\"canSidechain\":" << ((pins.n_audio () > 0 || pi->has_sidechain ()) ? "true" : "false")
	   << ",\"sidechainPins\":" << pins.n_audio ()
	   << ",\"hasSidechainInput\":" << (pi->has_sidechain () ? "true" : "false")
	   << ",\"sidechainPorts\":" << (io ? io->n_ports ().n_audio () : 0);
	uint32_t    sw_ppi = 0, sw_cid = 0;
	std::string sw_label;
	if (hxg_sidechain_switch (pi, sw_ppi, sw_cid, sw_label)) {
		std::shared_ptr<ARDOUR::AutomationControl> c = pi->automation_control (Evoral::Parameter (ARDOUR::PluginAutomation, 0, sw_cid));
		st << ",\"switch\":{\"parameterIndex\":" << sw_ppi << ",\"label\":" << hxg_jstr (sw_label) << ",\"on\":"
		   << ((c && c->get_value () > 0.5) ? "true" : "false") << "}";
	} else {
		st << ",\"switch\":null";
	}
	st << ",\"sources\":[";
	std::vector<HxgFeed> feeds = hxg_feeds (s, pi);
	for (size_t i = 0; i < feeds.size (); ++i) {
		const HxgFeed& f = feeds[i];
		st << (i ? "," : "") << "{\"trackId\":" << hxg_jstr (f.route->id ().to_s ()) << ",\"name\":" << hxg_jstr (f.route->name ())
		   << ",\"kind\":" << hxg_jstr (f.send ? "send" : "direct")
		   << ",\"tap\":" << hxg_jstr (f.post_fader ? "post_fader" : "pre_fader");
		if (f.send) {
			std::shared_ptr<ARDOUR::Send> snd = std::dynamic_pointer_cast<ARDOUR::Send> (f.send);
			st << ",\"sendName\":" << hxg_jstr (f.send->name ());
			if (snd && snd->gain_control ()) {
				st << ",\"sendDb\":" << hx_db_json (accurate_coefficient_to_dB (snd->gain_control ()->get_value ()));
			}
		}
		st << "}";
	}
	st << "]}";
	return st.str ();
}

static std::shared_ptr<ARDOUR::PluginInsert>
hxg_plugin (ARDOUR::Session& s, const std::string& rid, int index, std::shared_ptr<ARDOUR::Route>& route, std::string& err)
{
	route = route_by_mcp_id (s, rid);
	if (!route) {
		err = rid.empty () ? "Missing track_id" : "Route not found";
		return std::shared_ptr<ARDOUR::PluginInsert> ();
	}
	if (index < 0) {
		err = "plugin_index must be a whole number >= 0";
		return std::shared_ptr<ARDOUR::PluginInsert> ();
	}
	std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (route->nth_plugin ((uint32_t)index));
	if (!pi) {
		err = "No plug-in at that plugin_index on this track (track_get_info lists them)";
	}
	return pi;
}

static bool
hxg_index_arg (const pt::ptree& root, int& out)
{
	std::optional<double> v;
	if (!hx_arg_number (root, { "plugin_index", "pluginIndex" }, v) || !v || *v < 0 || std::floor (*v) != *v || *v > 100000) {
		return false;
	}
	out = (int)*v;
	return true;
}

static std::string
hxg_plugin_set_sidechain (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string rid = hx_route_id_arg (root);
	int               index = -1;
	if (rid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	if (!hxg_index_arg (root, index)) {
		return jsonrpc_error (id, -32602, "plugin_index must be a whole number >= 0");
	}
	/* source: a route id, or none ("", "none" or null) to stop feeding the sidechain */
	std::string src_id;
	if (const pt::ptree* sn = hx_arg_node (root, { "source_track_id", "sourceTrackId" })) {
		if (!sn->empty ()) {
			return jsonrpc_error (id, -32602, "source_track_id must be a route id string, \"none\" or null");
		}
		src_id = sn->data ();
		if (src_id == "none" || src_id == "null") {
			src_id.clear ();
		}
	} else {
		return jsonrpc_error (id, -32602, "Missing source_track_id (a route id, or \"none\" to disconnect)");
	}
	const std::string tap = hx_arg_string (root, { "tap" }).value_or ("pre_fader");
	if (tap != "pre_fader" && tap != "post_fader") {
		return jsonrpc_error (id, -32602, "tap must be \"pre_fader\" (after the source's plug-ins, before its fader: Live's \"Post FX\") or \"post_fader\"");
	}
	const bool use_switch = hx_arg_bool (root, { "set_switch", "setSwitch" }, true);

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 20000, [sess, rid, index, src_id, tap, use_switch, id] () -> std::string {
		ARDOUR::Session&               s = *sess;
		std::shared_ptr<ARDOUR::Route> route;
		std::string                    err;
		std::shared_ptr<ARDOUR::PluginInsert> pi = hxg_plugin (s, rid, index, route, err);
		if (!pi) {
			return jsonrpc_error (id, -32602, err);
		}
		if (s.actively_recording ()) {
			return jsonrpc_error (id, -32000, "The session is recording: sidechain routing waits until it stops");
		}
		std::shared_ptr<ARDOUR::Route> src;
		if (!src_id.empty ()) {
			src = route_by_mcp_id (s, src_id);
			if (!src) {
				return jsonrpc_error (id, -32602, "source_track_id: route not found");
			}
			if (src == route) {
				return jsonrpc_error (id, -32602, "A track cannot key its own plug-in's sidechain from itself (that is ordinary compression with extra latency)");
			}
			if (src->is_singleton () || src->is_auditioner ()) {
				return jsonrpc_error (id, -32602, "The master and monitor buses cannot feed a sidechain");
			}
			if (hxg_reaches (s, route, src)) {
				return jsonrpc_error (id, -32602, std::string ("Feedback: '") + route->name () + "' already feeds '" + src->name () + "', so '" + src->name () + "' cannot key it");
			}
			if (src->amp ()->input_streams ().n_audio () == 0) {
				return jsonrpc_error (id, -32602, "The source has no audio to send");
			}
			if (pi->sidechain_input_pins ().n_audio () == 0 && !pi->has_sidechain ()) {
				return jsonrpc_error (id, -32602, std::string ("'") + pi->name () + "' has no sidechain input pins: it cannot be keyed from another track");
			}
		}

		std::vector<std::string> was;
		for (auto const& f : hxg_feeds (s, pi)) {
			was.push_back (f.route->id ().to_s ());
		}

		/* what feeds it now goes AFTER the new feed is in place (checker fix): a send removed first frees its
		 * send id at once while its ports are unregistered later, so the new send got the same name and its
		 * ports failed to register ("Port already exists"), and the old feed was already gone */
		const std::vector<HxgFeed> old_feeds = hxg_feeds (s, pi);
		auto drop_old = [&] () {
			for (auto const& f : old_feeds) {
				if (f.send) {
					std::shared_ptr<ARDOUR::Send> snd = std::dynamic_pointer_cast<ARDOUR::Send> (f.send);
					if (snd) {
						snd->set_remove_on_disconnect (false);
					}
					f.route->remove_processor (f.send);
				}
			}
			if (std::shared_ptr<ARDOUR::IO> io = pi->sidechain_input ()) {
				for (auto const& f : old_feeds) { /* direct connections */
					if (f.send) {
						continue;
					}
					for (uint32_t i = 0; i < io->n_ports ().n_total (); ++i) {
						std::shared_ptr<ARDOUR::Port> p = io->nth (i);
						for (uint32_t k = 0; p && k < f.route->output ()->n_ports ().n_total (); ++k) {
							std::shared_ptr<ARDOUR::Port> o = f.route->output ()->nth (k);
							if (o && p->connected_to (o->name ())) {
								io->disconnect (p, o->name ());
							}
						}
					}
				}
			}
		};

		/* feed it from the source, then drop the old feeds */
		std::string switch_note;
		if (src) {
			if (!pi->has_sidechain () && !route->add_sidechain (pi)) {
				return jsonrpc_error (id, -32000, "Could not add a sidechain input to the plug-in (its pin configuration refused it)");
			}
			std::shared_ptr<ARDOUR::IO> io = pi->sidechain_input ();
			if (!io) {
				return jsonrpc_error (id, -32000, "The plug-in has no sidechain input after adding one");
			}
			if (io->n_ports ().n_audio () == 0) {
				io->add_port ("", ARDOUR::DataType::AUDIO);
			}
			const uint32_t nsc = io->n_ports ().n_audio ();
			if (nsc == 0) {
				return jsonrpc_error (id, -32000, "Could not add an audio port to the sidechain input");
			}

			std::shared_ptr<ARDOUR::Send> send (new ARDOUR::Send (s, src->pannable (), src->mute_master ()));
			const ARDOUR::ChanCount outs (src->amp ()->input_streams ());
			try {
				PBD::Mutex::Lock lm (ARDOUR::AudioEngine::instance ()->process_lock ());
				send->output ()->ensure_io (outs, false);
			} catch (...) {
				return jsonrpc_error (id, -32000, "Could not register the sidechain send's ports");
			}
			std::string    sendname    = send->name ();
			std::string::size_type last = sendname.find_last_not_of ("0123456789");
			if (last != std::string::npos) {
				send->output ()->set_pretty_name (string_compose ("SC %1 (%2)", src->name (), sendname.substr (last + 1)));
			}
			std::shared_ptr<ARDOUR::PortSet> ps (send->output ()->ports ());
			std::vector<std::shared_ptr<ARDOUR::Port>> sp;
			for (ARDOUR::PortSet::iterator i = ps->begin (ARDOUR::DataType::AUDIO); i != ps->end (ARDOUR::DataType::AUDIO); ++i) {
				sp.push_back (std::dynamic_pointer_cast<ARDOUR::Port> (*i));
			}
			const uint32_t nsend = sp.size ();
			if (nsend == 0) {
				return jsonrpc_error (id, -32000, "The sidechain send has no audio ports");
			}
			/* channel i of the source -> sidechain port i (wrapping both ways): a stereo source sums into a
			 * mono key, a mono source feeds every key port */
			for (uint32_t i = 0; i < std::max (nsend, nsc); ++i) {
				std::shared_ptr<ARDOUR::Port> a = sp[i % nsend];
				std::shared_ptr<ARDOUR::Port> b = io->audio (i % nsc);
				if (a && b && !a->connected_to (b->name ())) {
					a->connect (b->name ());
				}
			}
			if (src->add_processor (send, tap == "post_fader" ? ARDOUR::PostFader : ARDOUR::PreFader) != 0) {
				return jsonrpc_error (id, -32000, "The source track refused the sidechain send (the old feed is kept)");
			}
			send->set_remove_on_disconnect (true);
			drop_old ();
			uint32_t    sw_ppi = 0, sw_cid = 0;
			std::string sw_label;
			if (use_switch && hxg_sidechain_switch (pi, sw_ppi, sw_cid, sw_label)) {
				std::shared_ptr<ARDOUR::AutomationControl> c = pi->automation_control (Evoral::Parameter (ARDOUR::PluginAutomation, 0, sw_cid));
				if (c) {
					c->set_value (1.0, PBD::Controllable::NoGroup);
					switch_note = std::string ("; '") + sw_label + "' switched on";
				}
			}
		} else {
			drop_old ();
		}
		if (!src && use_switch) {
			uint32_t    sw_ppi = 0, sw_cid = 0;
			std::string sw_label;
			if (hxg_sidechain_switch (pi, sw_ppi, sw_cid, sw_label)) {
				std::shared_ptr<ARDOUR::AutomationControl> c = pi->automation_control (Evoral::Parameter (ARDOUR::PluginAutomation, 0, sw_cid));
				if (c) {
					c->set_value (0.0, PBD::Controllable::NoGroup);
					switch_note = std::string ("; '") + sw_label + "' switched off";
				}
			}
		}
		s.set_dirty ();

		std::ostringstream st;
		std::string        js = hxg_sidechain_json (s, route, (uint32_t)index, pi);
		st << "{\"previousSources\":[";
		for (size_t i = 0; i < was.size (); ++i) {
			st << (i ? "," : "") << hxg_jstr (was[i]);
		}
		st << "],\"undoable\":false,\"sidechain\":" << js << "}";
		const std::string text = src ? (std::string ("Sidechain of '") + pi->name () + "' on '" + route->name () + "' fed by '" + src->name () + "'" + switch_note)
		                             : (std::string ("Sidechain of '") + pi->name () + "' on '" + route->name () + "' no longer fed" + switch_note);
		return hx_result (id, text + " (not in the undo history: call again with the previous source to put it back)", st.str ());
	});
}

static std::string
hxg_plugin_get_sidechain (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string rid  = hx_route_id_arg (root);
	int               index = -1;
	const bool        have_index = hx_arg_node (root, { "plugin_index", "pluginIndex" }) != 0;
	if (have_index && !hxg_index_arg (root, index)) {
		return jsonrpc_error (id, -32602, "plugin_index must be a whole number >= 0");
	}
	if (have_index && rid.empty ()) {
		return jsonrpc_error (id, -32602, "plugin_index needs track_id");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, rid, index, have_index, id] () -> std::string {
		ARDOUR::Session& s = *sess;
		if (have_index) {
			std::shared_ptr<ARDOUR::Route> route;
			std::string                    err;
			std::shared_ptr<ARDOUR::PluginInsert> pi = hxg_plugin (s, rid, index, route, err);
			if (!pi) {
				return jsonrpc_error (id, -32602, err);
			}
			return hx_result (id, "Sidechain", std::string ("{\"sidechains\":[") + hxg_sidechain_json (s, route, (uint32_t)index, pi) + "]}");
		}
		std::vector<std::shared_ptr<ARDOUR::Route>> routes;
		if (!rid.empty ()) {
			std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (s, rid);
			if (!r) {
				return jsonrpc_error (id, -32602, "Route not found");
			}
			routes.push_back (r);
		} else {
			routes = hx_ordered_routes (s);
			if (s.master_out ()) {
				routes.push_back (s.master_out ());
			}
		}
		std::ostringstream st;
		st << "{\"sidechains\":[";
		bool first = true;
		for (auto const& r : routes) {
			std::shared_ptr<ARDOUR::Processor> p;
			for (uint32_t n = 0; (p = r->nth_plugin (n)); ++n) {
				std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (p);
				if (!pi) {
					continue;
				}
				/* the whole session: only plug-ins that can take a key; one track: all of them */
				if (rid.empty () && pi->sidechain_input_pins ().n_audio () == 0 && !pi->has_sidechain ()) {
					continue;
				}
				st << (first ? "" : ",") << hxg_sidechain_json (s, r, n, pi);
				first = false;
			}
		}
		st << "]}";
		return hx_result (id, "Sidechains", st.str ());
	});
}

/* ---- group tracks --------------------------------------------------------- */

static std::shared_ptr<ARDOUR::RouteGroup>
hxg_group (ARDOUR::Session& s, const std::string& gid)
{
	for (auto const& g : s.route_groups ()) {
		if (g->id ().to_s () == gid) {
			return g;
		}
	}
	return std::shared_ptr<ARDOUR::RouteGroup> ();
}

static std::string
hxg_group_json (const std::shared_ptr<ARDOUR::RouteGroup>& g)
{
	std::ostringstream             st;
	std::shared_ptr<ARDOUR::Route> bus = g->subgroup_bus ().lock ();
	st << "{\"groupId\":" << hxg_jstr (g->id ().to_s ()) << ",\"name\":" << hxg_jstr (g->name ());
	if (bus) {
		st << ",\"busId\":" << hxg_jstr (bus->id ().to_s ()) << ",\"busName\":" << hxg_jstr (bus->name ());
	} else {
		st << ",\"busId\":null,\"busName\":null";
	}
	st << ",\"shares\":{\"gain\":" << (g->is_gain () ? "true" : "false") << ",\"relative\":" << (g->is_relative () ? "true" : "false")
	   << ",\"mute\":" << (g->is_mute () ? "true" : "false") << ",\"solo\":" << (g->is_solo () ? "true" : "false")
	   << ",\"recenable\":" << (g->is_recenable () ? "true" : "false") << ",\"select\":" << (g->is_select () ? "true" : "false")
	   << ",\"color\":" << (g->is_color () ? "true" : "false") << "}"
	   << ",\"active\":" << (g->is_active () ? "true" : "false") << ",\"folded\":" << (g->is_hidden () ? "true" : "false")
	   << ",\"color\":\"" << hx_color_string (g->rgba ()) << "\",\"members\":[";
	std::vector<std::shared_ptr<ARDOUR::Route>> m (g->route_list ()->begin (), g->route_list ()->end ());
	std::stable_sort (m.begin (), m.end (), [] (std::shared_ptr<ARDOUR::Route> const& a, std::shared_ptr<ARDOUR::Route> const& b) {
		return a->presentation_info ().order () < b->presentation_info ().order ();
	});
	for (size_t i = 0; i < m.size (); ++i) {
		bool to_bus = bus && m[i]->output ()->connected_to (std::shared_ptr<const ARDOUR::IO> (bus->input ()));
		st << (i ? "," : "") << "{\"trackId\":" << hxg_jstr (m[i]->id ().to_s ()) << ",\"name\":" << hxg_jstr (m[i]->name ())
		   << ",\"routedToBus\":" << (to_bus ? "true" : "false") << "}";
	}
	st << "]}";
	return st.str ();
}

/* put the bus right above the group's topmost member and the members, in their order, right under it */
static void
hxg_tidy_order (ARDOUR::Session& s, const std::shared_ptr<ARDOUR::RouteGroup>& g)
{
	std::shared_ptr<ARDOUR::Route> bus = g->subgroup_bus ().lock ();
	std::vector<std::shared_ptr<ARDOUR::Route>> cur = hx_ordered_routes (s);
	std::vector<std::shared_ptr<ARDOUR::Route>> block, rest;
	std::shared_ptr<ARDOUR::RouteList>         mem = g->route_list ();
	long first = -1;
	for (size_t i = 0; i < cur.size (); ++i) {
		const bool is_member = std::find (mem->begin (), mem->end (), cur[i]) != mem->end ();
		if (is_member && first < 0) {
			first = (long)rest.size ();
		}
		if (is_member) {
			block.push_back (cur[i]);
		} else if (cur[i] != bus) {
			rest.push_back (cur[i]);
		}
	}
	if (first < 0) {
		return;
	}
	if (bus) {
		block.insert (block.begin (), bus);
	}
	rest.insert (rest.begin () + first, block.begin (), block.end ());
	ARDOUR::PresentationInfo::ChangeSuspender cs;
	ARDOUR::PresentationInfo::order_t         o = 0;
	for (auto const& r : rest) {
		r->set_presentation_order (o++);
	}
}

/* a member leaving its group: when it was routed to the group's bus, it goes to the master again; a member of a
 * plain route group (no bus), or one routed elsewhere, keeps its routing (checker fix: it was always rerouted) */
static void
hxg_to_master (ARDOUR::Session& s, const std::shared_ptr<ARDOUR::Route>& r, const std::shared_ptr<ARDOUR::Route>& bus)
{
	if (!bus || !r->output ()->connected_to (std::shared_ptr<const ARDOUR::IO> (bus->input ()))) {
		return;
	}
	r->output ()->disconnect ();
	if (s.master_out () && r != s.master_out ()) {
		r->output ()->connect_ports_to_bundle (s.master_out ()->input ()->bundle (), true, true);
	}
}

/* members for create/add: every id a reorderable route, none the master, none in a group already */
static std::string
hxg_members (ARDOUR::Session& s, const std::vector<std::string>& ids, const std::shared_ptr<ARDOUR::RouteGroup>& into, std::vector<std::shared_ptr<ARDOUR::Route>>& out)
{
	if (ids.empty ()) {
		return "track_ids must list at least one route id";
	}
	std::shared_ptr<ARDOUR::Route> bus = into ? into->subgroup_bus ().lock () : std::shared_ptr<ARDOUR::Route> ();
	for (auto const& tid : ids) {
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (s, tid);
		if (!r) {
			return std::string ("Route not found: ") + tid;
		}
		if (r->is_singleton () || r->is_auditioner ()) {
			return "The master and monitor buses cannot go in a group";
		}
		if (std::find (out.begin (), out.end (), r) != out.end ()) {
			return std::string ("track_ids lists a route twice: ") + tid;
		}
		if (r == bus) {
			return std::string ("'") + r->name () + "' is this group's own bus";
		}
		if (std::shared_ptr<ARDOUR::RouteGroup> og = r->route_group ()) {
			if (og == into) {
				return std::string ("'") + r->name () + "' is already in this group";
			}
			return std::string ("'") + r->name () + "' is in the group '" + og->name () + "': group_remove it from there first";
		}
		if (bus && (r->output ()->n_ports ().n_audio () != bus->input ()->n_ports ().n_audio ())) {
			std::ostringstream m;
			m << "'" << r->name () << "' has " << r->output ()->n_ports ().n_audio () << " output channel(s) and the group bus has "
			  << bus->input ()->n_ports ().n_audio () << " input(s): it cannot be routed to the bus";
			return m.str ();
		}
		if (bus && hxg_reaches (s, bus, r)) {
			return std::string ("Feedback: the group bus already feeds '") + r->name () + "'";
		}
		out.push_back (r);
	}
	return std::string ();
}

static std::string
hxg_group_create (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string              name = hx_arg_string (root, { "name" }).value_or ("");
	const std::vector<std::string> ids  = hxg_arg_strings (root, { "track_ids", "trackIds" });
	std::optional<bool>            gain, mute, solo, relative;
	if (name.empty ()) {
		return jsonrpc_error (id, -32602, "Missing name");
	}
	if (!hxg_arg_tribool (root, { "gain" }, gain) || !hxg_arg_tribool (root, { "mute" }, mute) || !hxg_arg_tribool (root, { "solo" }, solo)
	    || !hxg_arg_tribool (root, { "relative" }, relative)) {
		return jsonrpc_error (id, -32602, "gain, mute, solo and relative must be true or false");
	}
	uint32_t rgba = 0;
	const std::optional<std::string> color = hx_arg_string (root, { "color" });
	if (color && !color->empty () && !hx_parse_color (*color, rgba)) {
		return jsonrpc_error (id, -32602, "color must be \"#rrggbb\"");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 30000, [sess, name, ids, gain, mute, solo, relative, color, rgba, id] () -> std::string {
		ARDOUR::Session& s = *sess;
		if (s.actively_recording ()) {
			return jsonrpc_error (id, -32000, "The session is recording: grouping waits until it stops");
		}
		for (auto const& g : s.route_groups ()) {
			if (g->name () == name) {
				return jsonrpc_error (id, -32602, std::string ("A group called '") + name + "' exists already");
			}
		}
		std::vector<std::shared_ptr<ARDOUR::Route>> members;
		const std::string err = hxg_members (s, ids, std::shared_ptr<ARDOUR::RouteGroup> (), members);
		if (!err.empty ()) {
			return jsonrpc_error (id, -32602, err);
		}
		uint32_t nout = 0;
		for (auto const& r : members) {
			if (r->output ()->n_ports ().n_midi () > 0 && r->output ()->n_ports ().n_audio () == 0) {
				return jsonrpc_error (id, -32602, std::string ("'") + r->name () + "' has only MIDI outputs: a group bus here is audio");
			}
			if (nout && r->output ()->n_ports ().n_audio () != nout) {
				return jsonrpc_error (id, -32602, "The tracks have different numbers of output channels: one group bus cannot take them all");
			}
			nout = r->output ()->n_ports ().n_audio ();
		}

		std::shared_ptr<ARDOUR::RouteGroup> g = s.new_route_group (name);
		if (!g) {
			return jsonrpc_error (id, -32000, "Could not make the route group");
		}
		g->set_active (true, 0);
		g->set_relative (relative.value_or (true), 0);
		g->set_gain (gain.value_or (false));
		g->set_mute (mute.value_or (false));
		g->set_solo (solo.value_or (false));
		g->set_recenable (false);
		g->set_select (true);
		g->set_route_active (false);
		g->set_color (false);
		g->set_monitoring (false);
		g->set_hidden (false, 0);
		if (color && !color->empty ()) {
			g->set_rgba (rgba);
		}
		s.add_route_group (g);
		for (auto const& r : members) {
			g->add (r);
		}
		if (!g->can_subgroup (false, ARDOUR::PreFader)) {
			s.remove_route_group (g);
			return jsonrpc_error (id, -32000, "Ardour refused to make a subgroup bus for these tracks (different output types or channel counts)");
		}
		g->make_subgroup (false, ARDOUR::PreFader);
		std::shared_ptr<ARDOUR::Route> bus = g->subgroup_bus ().lock ();
		if (!bus) {
			s.remove_route_group (g);
			for (auto const& r : members) {
				hxg_to_master (s, r, bus);
			}
			return jsonrpc_error (id, -32000, "Could not make the group bus");
		}
		if (color && !color->empty ()) {
			bus->presentation_info ().set_color (rgba);
		}
		hxg_tidy_order (s, g);
		s.set_dirty ();
		return hx_result (id, std::string ("Group '") + name + "' made: " + std::to_string (members.size ()) + " track(s) routed to its bus (not in the undo history: group_delete undoes it)",
		                  std::string ("{\"group\":") + hxg_group_json (g) + ",\"undoable\":false}");
	});
}

static std::string
hxg_group_add (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string              gid = hx_arg_string (root, { "group_id", "groupId" }).value_or ("");
	const std::vector<std::string> ids = hxg_arg_strings (root, { "track_ids", "trackIds" });
	if (gid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing group_id (group_list gives them)");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 30000, [sess, gid, ids, id] () -> std::string {
		ARDOUR::Session&                    s = *sess;
		std::shared_ptr<ARDOUR::RouteGroup> g = hxg_group (s, gid);
		if (!g) {
			return jsonrpc_error (id, -32602, "Group not found");
		}
		std::vector<std::shared_ptr<ARDOUR::Route>> members;
		const std::string err = hxg_members (s, ids, g, members);
		if (!err.empty ()) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::Route> bus = g->subgroup_bus ().lock ();
		for (auto const& r : members) {
			g->add (r);
			if (bus) {
				r->output ()->connect_ports_to_bundle (bus->input ()->bundle (), true, true);
			}
		}
		hxg_tidy_order (s, g);
		s.set_dirty ();
		return hx_result (id, std::to_string (members.size ()) + " track(s) added to '" + g->name () + "'" + (bus ? " and routed to its bus" : "") + " (not in the undo history: group_remove undoes it)",
		                  std::string ("{\"group\":") + hxg_group_json (g) + ",\"undoable\":false}");
	});
}

/* the bus's own plug-ins and sends go with it: removing one that has any needs confirm */
static bool
hxg_bus_has_work (const std::shared_ptr<ARDOUR::Route>& bus)
{
	return bus && (bus->nth_plugin (0) || bus->nth_send (0));
}

static std::string
hxg_dissolve (ARDOUR::Session& s, const std::shared_ptr<ARDOUR::RouteGroup>& g, std::vector<std::string>& moved)
{
	std::shared_ptr<ARDOUR::Route>              bus = g->subgroup_bus ().lock ();
	std::vector<std::shared_ptr<ARDOUR::Route>> m (g->route_list ()->begin (), g->route_list ()->end ());
	const std::string                           name = g->name ();
	for (auto const& r : m) {
		g->remove (r);
		hxg_to_master (s, r, bus);
		moved.push_back (r->id ().to_s ());
	}
	s.remove_route_group (g);
	if (bus) {
		s.remove_route (bus);
	}
	return name;
}

static std::string
hxg_group_remove (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string              gid = hx_arg_string (root, { "group_id", "groupId" }).value_or ("");
	const std::vector<std::string> ids = hxg_arg_strings (root, { "track_ids", "trackIds" });
	const bool                     confirm = hx_arg_bool (root, { "confirm" }, false);
	if (gid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing group_id (group_list gives them)");
	}
	if (ids.empty ()) {
		return jsonrpc_error (id, -32602, "track_ids must list at least one member (group_delete ungroups them all)");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 30000, [sess, gid, ids, confirm, id] () -> std::string {
		ARDOUR::Session&                    s = *sess;
		std::shared_ptr<ARDOUR::RouteGroup> g = hxg_group (s, gid);
		if (!g) {
			return jsonrpc_error (id, -32602, "Group not found");
		}
		std::vector<std::shared_ptr<ARDOUR::Route>> rm;
		for (auto const& tid : ids) {
			std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (s, tid);
			if (!r) {
				return jsonrpc_error (id, -32602, std::string ("Route not found: ") + tid);
			}
			if (r->route_group () != g) {
				return jsonrpc_error (id, -32602, std::string ("'") + r->name () + "' is not in the group '" + g->name () + "'");
			}
			if (std::find (rm.begin (), rm.end (), r) == rm.end ()) {
				rm.push_back (r);
			}
		}
		std::shared_ptr<ARDOUR::Route> bus = g->subgroup_bus ().lock ();
		const bool                     empties = rm.size () >= g->size ();
		if (empties && hxg_bus_has_work (bus) && !confirm) {
			return jsonrpc_error (id, -32602, std::string ("That empties '") + g->name () + "', and its bus (with its plug-ins or sends) goes with it, which cannot be undone: pass confirm:true after asking the person");
		}
		std::vector<std::string> moved;
		if (empties) {
			const std::string name = hxg_dissolve (s, g, moved);
			s.set_dirty ();
			return hx_result (id, std::string ("Group '") + name + "' emptied and removed with its bus; its tracks go to the master again (not in the undo history)",
			                  std::string ("{\"group\":null,\"dissolved\":true,\"removed\":") + std::to_string (moved.size ()) + ",\"undoable\":false}");
		}
		for (auto const& r : rm) {
			g->remove (r);
			hxg_to_master (s, r, bus);
		}
		s.set_dirty ();
		return hx_result (id, std::to_string (rm.size ()) + " track(s) taken out of '" + g->name () + "': they go to the master again (not in the undo history: group_add undoes it)",
		                  std::string ("{\"group\":") + hxg_group_json (g) + ",\"dissolved\":false,\"removed\":" + std::to_string (rm.size ()) + ",\"undoable\":false}");
	});
}

static std::string
hxg_group_delete (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string gid     = hx_arg_string (root, { "group_id", "groupId" }).value_or ("");
	const bool        confirm = hx_arg_bool (root, { "confirm" }, false);
	if (gid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing group_id (group_list gives them)");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 30000, [sess, gid, confirm, id] () -> std::string {
		ARDOUR::Session&                    s = *sess;
		std::shared_ptr<ARDOUR::RouteGroup> g = hxg_group (s, gid);
		if (!g) {
			return jsonrpc_error (id, -32602, "Group not found");
		}
		if (hxg_bus_has_work (g->subgroup_bus ().lock ()) && !confirm) {
			return jsonrpc_error (id, -32602, std::string ("The bus of '") + g->name () + "' has plug-ins or sends that go with it, which cannot be undone: pass confirm:true after asking the person");
		}
		std::vector<std::string> moved;
		const std::string        name = hxg_dissolve (s, g, moved);
		s.set_dirty ();
		std::ostringstream st;
		st << "{\"name\":" << hxg_jstr (name) << ",\"ungrouped\":[";
		for (size_t i = 0; i < moved.size (); ++i) {
			st << (i ? "," : "") << hxg_jstr (moved[i]);
		}
		st << "],\"undoable\":false}";
		return hx_result (id, std::string ("Ungrouped '") + name + "': its bus is removed and its tracks go to the master again (not in the undo history: group_create makes it again)", st.str ());
	});
}

static std::string
hxg_group_set (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string gid = hx_arg_string (root, { "group_id", "groupId" }).value_or ("");
	if (gid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing group_id (group_list gives them)");
	}
	std::optional<bool> gain, mute, solo, relative, active, folded;
	if (!hxg_arg_tribool (root, { "gain" }, gain) || !hxg_arg_tribool (root, { "mute" }, mute) || !hxg_arg_tribool (root, { "solo" }, solo)
	    || !hxg_arg_tribool (root, { "relative" }, relative) || !hxg_arg_tribool (root, { "active" }, active) || !hxg_arg_tribool (root, { "folded" }, folded)) {
		return jsonrpc_error (id, -32602, "gain, mute, solo, relative, active and folded must be true or false");
	}
	const std::optional<std::string> name  = hx_arg_string (root, { "name" });
	const std::optional<std::string> color = hx_arg_string (root, { "color" });
	uint32_t                         rgba  = 0;
	if (color && !hx_parse_color (*color, rgba)) {
		return jsonrpc_error (id, -32602, "color must be \"#rrggbb\"");
	}
	if (name && name->empty ()) {
		return jsonrpc_error (id, -32602, "name cannot be empty");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, gid, gain, mute, solo, relative, active, folded, name, color, rgba, id] () -> std::string {
		ARDOUR::Session&                    s = *sess;
		std::shared_ptr<ARDOUR::RouteGroup> g = hxg_group (s, gid);
		if (!g) {
			return jsonrpc_error (id, -32602, "Group not found");
		}
		std::shared_ptr<ARDOUR::Route> bus = g->subgroup_bus ().lock ();
		if (name && *name != g->name ()) {
			for (auto const& o : s.route_groups ()) {
				if (o != g && o->name () == *name) {
					return jsonrpc_error (id, -32602, std::string ("A group called '") + *name + "' exists already");
				}
			}
			g->set_name (*name);
			if (bus) {
				bus->set_name (*name);
			}
		}
		if (gain) { g->set_gain (*gain); }
		if (mute) { g->set_mute (*mute); }
		if (solo) { g->set_solo (*solo); }
		if (relative) { g->set_relative (*relative, 0); }
		if (active) { g->set_active (*active, 0); }
		if (folded) { g->set_hidden (*folded, 0); }
		if (color) {
			g->set_rgba (rgba);
			if (bus) {
				bus->presentation_info ().set_color (rgba);
			}
		}
		s.set_dirty ();
		return hx_result (id, std::string ("Group '") + g->name () + "' updated (not in the undo history)", std::string ("{\"group\":") + hxg_group_json (g) + ",\"undoable\":false}");
	});
}

static std::string
hxg_group_list (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& id)
{
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, id] () -> std::string {
		std::ostringstream st;
		st << "{\"groups\":[";
		bool first = true;
		for (auto const& g : sess->route_groups ()) {
			st << (first ? "" : ",") << hxg_group_json (g);
			first = false;
		}
		st << "]}";
		return hx_result (id, "Groups", st.str ());
	});
}

static bool
dispatch_hx_groups_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "plugin/set_sidechain") {
		response = hx_guarded (id, [&] () { return hxg_plugin_set_sidechain (session, loop, root, id); });
	} else if (tool_name == "plugin/get_sidechain") {
		response = hx_guarded (id, [&] () { return hxg_plugin_get_sidechain (session, loop, root, id); });
	} else if (tool_name == "group/create") {
		response = hx_guarded (id, [&] () { return hxg_group_create (session, loop, root, id); });
	} else if (tool_name == "group/add") {
		response = hx_guarded (id, [&] () { return hxg_group_add (session, loop, root, id); });
	} else if (tool_name == "group/remove") {
		response = hx_guarded (id, [&] () { return hxg_group_remove (session, loop, root, id); });
	} else if (tool_name == "group/delete") {
		response = hx_guarded (id, [&] () { return hxg_group_delete (session, loop, root, id); });
	} else if (tool_name == "group/set") {
		response = hx_guarded (id, [&] () { return hxg_group_set (session, loop, root, id); });
	} else if (tool_name == "group/list") {
		response = hx_guarded (id, [&] () { return hxg_group_list (session, loop, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- region_fx_* ----------------------------------------------------- */

static std::string
hx_region_fx_list_json (const std::shared_ptr<ARDOUR::AudioRegion>& ar)
{
	std::ostringstream ss;
	ss << "[";
	bool     first = true;
	uint32_t n     = (uint32_t)ar->n_region_fx ();
	for (uint32_t i = 0; i < n; ++i) {
		std::shared_ptr<ARDOUR::RegionFxPlugin> rfx = ar->nth_plugin (i);
		if (!rfx) {
			break;
		}
		if (!first) {
			ss << ",";
		}
		first = false;
		std::string pid;
		if (std::shared_ptr<ARDOUR::Plugin> pip = rfx->plugin ()) {
			if (ARDOUR::PluginInfoPtr info = pip->get_info ()) {
				pid = plugin_catalog_id (info);
			} else {
				pid = plugin_type_token (rfx->type ()) + ":" + pip->unique_id ();
			}
		}
		ss << "{\"index\":" << i
		   << ",\"name\":\"" << json_escape (rfx->name ()) << "\""
		   << ",\"plugin_id\":\"" << json_escape (pid) << "\""
		   << ",\"enabled\":" << (rfx->enabled () ? "true" : "false")
		   << "}";
	}
	ss << "]";
	return ss.str ();
}

static std::string
hx_region_fx_list (const pt::ptree& root, const std::string& id)
{
	std::string err;
	std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (root, err);
	if (!ar) {
		return jsonrpc_error (id, -32602, err);
	}
	std::ostringstream st;
	st << "{\"regionId\":\"" << json_escape (ar->id ().to_s ()) << "\""
	   << ",\"regionName\":\"" << json_escape (ar->name ()) << "\""
	   << ",\"fx\":" << hx_region_fx_list_json (ar)
	   << "}";
	return hx_result (id, "Region effects listed", st.str ());
}

static std::string
hx_region_fx_add (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string err;
	std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (root, err);
	if (!ar) {
		return jsonrpc_error (id, -32602, err);
	}
	std::optional<std::string> plugin_id_opt = hx_arg_string (root, { "plugin_id", "pluginId" });
	if (!plugin_id_opt || plugin_id_opt->empty ()) {
		return jsonrpc_error (id, -32602, "Missing plugin_id");
	}
	std::optional<double> pos_opt;
	if (!hx_arg_number (root, { "position" }, pos_opt)) {
		return jsonrpc_error (id, -32602, "Invalid position (expected >= 0)");
	}
	if (pos_opt && *pos_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid position (expected >= 0)");
	}

	ARDOUR::PluginManager& manager = ARDOUR::PluginManager::instance ();
	ARDOUR::PluginInfoPtr  info;
	std::string            resolve_error;
	if (!resolve_plugin_info_for_add (manager, *plugin_id_opt, "", "", info, resolve_error)) {
		return jsonrpc_error (id, -32602, resolve_error.empty () ? "Could not resolve plugin" : resolve_error);
	}

	std::shared_ptr<ARDOUR::RegionFxPlugin> rfx;
	std::string                             add_error;
	bool                                    add_ok = false;

	auto perform_add = [&] () {
		const ARDOUR::PluginPtr plugin = info->load (session);
		if (!plugin) {
			add_error = "Failed to load plugin";
			return;
		}
		rfx.reset (new ARDOUR::RegionFxPlugin (session, ar->time_domain (), plugin));
		std::shared_ptr<ARDOUR::RegionFxPlugin> before_pos;
		if (pos_opt) {
			before_pos = ar->nth_plugin ((uint32_t)llround (*pos_opt));
		}
		XMLNode& before = ar->get_state ();
		if (!ar->add_plugin (rfx, before_pos)) {
			delete &before;
			add_error = "Failed to add plugin to region";
			rfx.reset ();
			return;
		}
		XMLNode& after = ar->get_state ();
		session.begin_reversible_command ("add region effect");
		session.add_command (new MementoCommand<ARDOUR::Region> (*ar.get (), &before, &after));
		session.commit_reversible_command ();
		session.set_dirty ();
		add_ok = true;
	};

#ifdef __APPLE__
	if (loop) {
		std::mutex              m;
		std::condition_variable cv;
		bool                    done = false;
		const bool queued = loop->call_slot (MISSING_INVALIDATOR, [&] () {
			perform_add ();
			std::lock_guard<std::mutex> lk (m);
			done = true;
			cv.notify_one (); });
		if (queued) {
			std::unique_lock<std::mutex> lk (m);
			cv.wait (lk, [&] { return done; });
		} else {
			perform_add ();
		}
	} else {
		perform_add ();
	}
#else
	perform_add ();
#endif

	if (!add_ok || !rfx) {
		return jsonrpc_error (id, -32000, add_error.empty () ? "Failed to add plugin to region" : add_error);
	}

	int inserted_index = -1;
	for (uint32_t i = 0; i < (uint32_t)ar->n_region_fx (); ++i) {
		if (ar->nth_plugin (i) == rfx) {
			inserted_index = (int)i;
			break;
		}
	}

	std::ostringstream st;
	st << "{\"regionId\":\"" << json_escape (ar->id ().to_s ()) << "\""
	   << ",\"regionName\":\"" << json_escape (ar->name ()) << "\""
	   << ",\"index\":" << inserted_index
	   << ",\"plugin\":{\"plugin_id\":\"" << json_escape (plugin_catalog_id (info)) << "\""
	   << ",\"name\":\"" << json_escape (rfx->name ()) << "\""
	   << ",\"enabled\":" << (rfx->enabled () ? "true" : "false")
	   << "}"
	   << ",\"fx\":" << hx_region_fx_list_json (ar)
	   << "}";
	return hx_result (id, "Region effect added", st.str ());
}

static std::string
hx_region_fx_remove (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	std::string err;
	std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (root, err);
	if (!ar) {
		return jsonrpc_error (id, -32602, err);
	}
	std::optional<double> idx_opt;
	if (!hx_arg_number (root, { "index" }, idx_opt) || !idx_opt || *idx_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid index (expected >= 0)");
	}
	const uint32_t                          idx = (uint32_t)llround (*idx_opt);
	std::shared_ptr<ARDOUR::RegionFxPlugin> rfx = ar->nth_plugin (idx);
	if (!rfx) {
		return jsonrpc_error (id, -32602, "Region effect not found");
	}
	const std::string removed_name    = rfx->name ();
	const bool        removed_enabled = rfx->enabled ();

	XMLNode& before = ar->get_state ();
	if (!ar->remove_plugin (rfx)) {
		delete &before;
		return jsonrpc_error (id, -32000, "Failed to remove region effect");
	}
	XMLNode& after = ar->get_state ();
	session.begin_reversible_command ("remove region effect");
	session.add_command (new MementoCommand<ARDOUR::Region> (*ar.get (), &before, &after));
	session.commit_reversible_command ();

	std::ostringstream st;
	st << "{\"removed\":true"
	   << ",\"regionId\":\"" << json_escape (ar->id ().to_s ()) << "\""
	   << ",\"regionName\":\"" << json_escape (ar->name ()) << "\""
	   << ",\"index\":" << idx
	   << ",\"removedPlugin\":{\"name\":\"" << json_escape (removed_name) << "\""
	   << ",\"enabled\":" << (removed_enabled ? "true" : "false")
	   << "}"
	   << ",\"fx\":" << hx_region_fx_list_json (ar)
	   << "}";
	return hx_result (id, "Region effect removed", st.str ());
}

static std::string
hx_region_fx_set_enabled (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	std::string err;
	std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (root, err);
	if (!ar) {
		return jsonrpc_error (id, -32602, err);
	}
	std::optional<double> idx_opt;
	if (!hx_arg_number (root, { "index" }, idx_opt) || !idx_opt || *idx_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid index (expected >= 0)");
	}
	const std::optional<bool> enabled = get_optional_std<bool> (root, "params.arguments.enabled");
	if (!enabled) {
		return jsonrpc_error (id, -32602, "Missing enabled boolean");
	}
	const uint32_t                          idx = (uint32_t)llround (*idx_opt);
	std::shared_ptr<ARDOUR::RegionFxPlugin> rfx = ar->nth_plugin (idx);
	if (!rfx) {
		return jsonrpc_error (id, -32602, "Region effect not found");
	}

	XMLNode& before = ar->get_state ();
	if (!ar->set_plugin_enabled (rfx, *enabled)) {
		delete &before;
		return jsonrpc_error (id, -32000, "Failed to update region effect enabled state");
	}
	XMLNode& after = ar->get_state ();
	session.begin_reversible_command ("toggle region effect");
	session.add_command (new MementoCommand<ARDOUR::Region> (*ar.get (), &before, &after));
	session.commit_reversible_command ();

	std::ostringstream st;
	st << "{\"regionId\":\"" << json_escape (ar->id ().to_s ()) << "\""
	   << ",\"regionName\":\"" << json_escape (ar->name ()) << "\""
	   << ",\"index\":" << idx
	   << ",\"pluginName\":\"" << json_escape (rfx->name ()) << "\""
	   << ",\"enabled\":" << (rfx->enabled () ? "true" : "false")
	   << "}";
	return hx_result (id, "Region effect enabled state updated", st.str ());
}

static std::string
hx_region_fx_get_description (const pt::ptree& root, const std::string& id)
{
	std::string err;
	std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (root, err);
	if (!ar) {
		return jsonrpc_error (id, -32602, err);
	}
	std::optional<double> idx_opt;
	if (!hx_arg_number (root, { "index" }, idx_opt) || !idx_opt || *idx_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid index (expected >= 0)");
	}
	const uint32_t                          idx = (uint32_t)llround (*idx_opt);
	std::shared_ptr<ARDOUR::RegionFxPlugin> rfx = ar->nth_plugin (idx);
	if (!rfx) {
		return jsonrpc_error (id, -32602, "Region effect not found");
	}
	std::string desc_err;
	std::string structured = plug_insert_base_descriptor_json (rfx, (int)idx, rfx->name (), rfx->name (), rfx->enabled (), rfx->enabled (), &desc_err);
	if (structured.empty ()) {
		return jsonrpc_error (id, -32602, desc_err.empty () ? "Could not describe region effect" : desc_err);
	}
	return hx_result (id, "Region effect descriptor", structured);
}

static std::string
hx_region_fx_set_parameter (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	std::string err;
	std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (root, err);
	if (!ar) {
		return jsonrpc_error (id, -32602, err);
	}
	std::optional<double> idx_opt, ctrl_opt, val_opt;
	if (!hx_arg_number (root, { "index" }, idx_opt) || !idx_opt || *idx_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid index (expected >= 0)");
	}
	if (!hx_arg_number (root, { "control", "controlId" }, ctrl_opt) || !ctrl_opt || *ctrl_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid control (expected >= 0)");
	}
	if (!hx_arg_number (root, { "value" }, val_opt) || !val_opt || !std::isfinite (*val_opt)) {
		return jsonrpc_error (id, -32602, "Invalid parameter value");
	}
	const uint32_t                          idx = (uint32_t)llround (*idx_opt);
	std::shared_ptr<ARDOUR::RegionFxPlugin> rfx = ar->nth_plugin (idx);
	if (!rfx) {
		return jsonrpc_error (id, -32602, "Region effect not found");
	}
	std::shared_ptr<ARDOUR::Plugin> pip = rfx->plugin ();
	if (!pip) {
		return jsonrpc_error (id, -32602, "Plugin instance unavailable");
	}

	const uint32_t resolved_control_id      = (uint32_t)llround (*ctrl_opt);
	int            resolved_parameter_index = -1;
	bool           ok                       = false;
	for (uint32_t ppi = 0; ppi < pip->parameter_count (); ++ppi) {
		const uint32_t cid = pip->nth_parameter (ppi, ok);
		if (ok && cid == resolved_control_id) {
			resolved_parameter_index = (int)ppi;
			break;
		}
	}
	if (resolved_parameter_index < 0) {
		return jsonrpc_error (id, -32602, "control not found");
	}

	ARDOUR::ParameterDescriptor pd;
	if (pip->get_parameter_descriptor (resolved_control_id, pd) != 0) {
		return jsonrpc_error (id, -32602, "Could not read parameter descriptor");
	}
	if (!(pip->parameter_is_input (resolved_control_id) || pip->parameter_is_control (resolved_control_id))) {
		return jsonrpc_error (id, -32602, "Parameter is not writable");
	}

	std::shared_ptr<ARDOUR::AutomationControl> c =
	    std::dynamic_pointer_cast<ARDOUR::AutomationControl> (rfx->control (Evoral::Parameter (ARDOUR::PluginAutomation, 0, resolved_control_id)));
	if (!c) {
		return jsonrpc_error (id, -32602, "Parameter automation control not available");
	}

	const double new_value = std::max (c->lower (), std::min (c->upper (), *val_opt));
	c->set_value (new_value, PBD::Controllable::NoGroup);
	session.set_dirty ();

	const double current_value     = c->get_value ();
	const double current_interface = c->internal_to_interface (current_value);

	std::ostringstream st;
	st << "{\"regionId\":\"" << json_escape (ar->id ().to_s ()) << "\""
	   << ",\"regionName\":\"" << json_escape (ar->name ()) << "\""
	   << ",\"index\":" << idx
	   << ",\"pluginName\":\"" << json_escape (rfx->name ()) << "\""
	   << ",\"parameterIndex\":" << resolved_parameter_index
	   << ",\"controlId\":" << resolved_control_id
	   << ",\"label\":\"" << json_escape (pd.label) << "\""
	   << ",\"value\":" << current_value
	   << ",\"interface\":" << current_interface
	   << "}";
	return hx_result (id, "Region effect parameter updated", st.str ());
}



static bool hx2_unknown_args (const pt::ptree& root, std::initializer_list<const char*> allowed, std::string& bad);

/* ------------------------------------------------------------------------
 * Hypnomix: stems_export (dry, pre_fader, post_fader, via_master batch job)
 * ------------------------------------------------------------------------ */

class HxRouteCaptureChannel : public ARDOUR::ExportChannel
{
public:
	struct Remover {
		std::shared_ptr<ARDOUR::Route>              route;
		std::shared_ptr<ARDOUR::CapturingProcessor> proc;
		Remover (std::shared_ptr<ARDOUR::Route> r, std::shared_ptr<ARDOUR::CapturingProcessor> p)
			: route (r), proc (p) {}
		~Remover () {
			if (route && proc) {
				route->remove_processor (proc);
			}
		}
	};

	HxRouteCaptureChannel (std::shared_ptr<ARDOUR::CapturingProcessor> proc,
	                       ARDOUR::DataType                            type,
	                       size_t                                      channel,
	                       std::shared_ptr<Remover>                    remover)
		: _proc (proc), _type (type), _channel (channel), _remover (remover) {}

	void prepare_export (samplecnt_t max_samples, ARDOUR::sampleoffset_t) override {
		if (_proc) {
			_proc->set_block_size (max_samples);
		}
	}
	void read (ARDOUR::Buffer const*& buf, samplecnt_t) const override {
		ARDOUR::Buffer const& buffer = _proc->get_capture_buffers ().get_available (_type, _channel);
		buf = &buffer;
	}
	bool empty () const override { return false; }
	bool audio () const override { return _proc && _proc->input_streams ().n_audio () > 0; }
	bool midi () const override { return _proc && _proc->input_streams ().n_midi () > 0; }
	std::string state_node_name () const override { return "HxRouteCaptureChannel"; }
	void get_state (XMLNode*) const override {}
	void set_state (XMLNode*, ARDOUR::Session&) override {}
	bool operator< (ARDOUR::ExportChannel const& other) const override {
		const HxRouteCaptureChannel* o = dynamic_cast<const HxRouteCaptureChannel*> (&other);
		if (!o) {
			return this < &other;
		}
		if (_proc.get () != o->_proc.get ()) {
			return _proc.get () < o->_proc.get ();
		}
		if (_type != o->_type) {
			return _type < o->_type;
		}
		return _channel < o->_channel;
	}

private:
	std::shared_ptr<ARDOUR::CapturingProcessor> _proc;
	ARDOUR::DataType                            _type;
	size_t                                      _channel;
	std::shared_ptr<Remover>                    _remover;
};

static void
hx_stems_restore_state (ARDOUR::Session& s, HxExportJob& job)
{
	if (!job.saved_solos.empty ()) {
		for (auto const& kv : job.saved_solos) {
			std::shared_ptr<ARDOUR::Route> r = kv.first.lock ();
			if (r && r->solo_control ()) {
				s.set_control (r->solo_control (), kv.second ? 1.0 : 0.0, PBD::Controllable::NoGroup);
			}
		}
		job.saved_solos.clear ();
	}
	if (!job.saved_master_plugins.empty ()) {
		for (auto const& kv : job.saved_master_plugins) {
			std::shared_ptr<ARDOUR::Processor> p = kv.first.lock ();
			if (p) {
				p->enable (kv.second);
			}
		}
		job.saved_master_plugins.clear ();
	}
}

static bool
hx_stems_start_current_stem (ARDOUR::Session& s, const std::shared_ptr<HxExportJob>& job, std::string& err_out)
{
	if (job->stem_index >= job->stems.size ()) {
		err_out = "No remaining stems to export.";
		return false;
	}
	HxStemItem& item = job->stems[job->stem_index];
	std::shared_ptr<ARDOUR::Route> route = item.route;
	if (!route) {
		err_out = "Track is no longer available.";
		return false;
	}

	if (job->tap == "via_master") {
		std::shared_ptr<ARDOUR::RouteList const> rl = s.get_routes ();
		if (rl) {
			for (auto const& r : *rl) {
				if (r && !r->is_master () && !r->is_monitor () && r->solo_control ()) {
					const bool want = (r.get () == route.get ());
					s.set_control (r->solo_control (), want ? 1.0 : 0.0, PBD::Controllable::NoGroup);
				}
			}
		}
		hx_settle_queued_changes (s, job->loop, 5000);
	}

	std::shared_ptr<ARDOUR::ExportProfileManager> mgr_ptr (new ARDOUR::ExportProfileManager (s, ARDOUR::ExportProfileManager::RangeExport));
	ARDOUR::ExportProfileManager& mgr = *mgr_ptr;
	ARDOUR::ExportPresetPtr wav;
	for (auto const& p : mgr.get_presets ()) {
		if (p->id ().to_s () == "75969a1c-3133-4694-864b-a1fa50e43348") {
			wav = p;
		}
	}
	if (!wav) {
		err_out = "The WAV export preset is not installed.";
		return false;
	}
	mgr.load_preset (wav);

	mgr.clear_channel_configs ();
	ARDOUR::ExportProfileManager::ChannelConfigStatePtr state = mgr.add_channel_config ();

	if (job->tap == "dry" || job->tap == "pre_fader") {
		const bool pre_fader = (job->tap == "pre_fader");
		std::shared_ptr<ARDOUR::CapturingProcessor> proc = route->add_export_point (pre_fader);
		if (!proc) {
			err_out = "Could not attach export capture point to track.";
			return false;
		}
		const uint32_t n_audio = proc->input_streams ().n_audio ();
		if (n_audio == 0) {
			route->remove_processor (proc);
			err_out = "Track has no audio channels at the selected tap.";
			return false;
		}
		std::shared_ptr<HxRouteCaptureChannel::Remover> remover (new HxRouteCaptureChannel::Remover (route, proc));
		for (uint32_t i = 0; i < n_audio; ++i) {
			ARDOUR::ExportChannelPtr ch (new HxRouteCaptureChannel (proc, ARDOUR::DataType::AUDIO, i, remover));
			state->config->register_channel (ch);
		}
		state->config->set_name (route->name ());
	} else if (job->tap == "post_fader") {
		const uint32_t n_audio = route->n_outputs ().n_audio ();
		for (uint32_t i = 0; i < n_audio; ++i) {
			std::shared_ptr<ARDOUR::AudioPort> port = route->output ()->audio (i);
			if (!port) {
				continue;
			}
			ARDOUR::ExportChannelPtr ch (new ARDOUR::PortExportChannel ());
			static_cast<ARDOUR::PortExportChannel*> (ch.get ())->add_port (port);
			state->config->register_channel (ch);
		}
		if (state->config->get_n_chans () == 0) {
			err_out = "Track output ports are not available.";
			return false;
		}
		state->config->set_name (route->name ());
	} else if (job->tap == "via_master") {
		std::shared_ptr<ARDOUR::Route> master = s.master_out ();
		if (!master) {
			err_out = "The session has no master bus.";
			return false;
		}
		const uint32_t n_audio = master->n_outputs ().n_audio ();
		for (uint32_t i = 0; i < n_audio; ++i) {
			std::shared_ptr<ARDOUR::AudioPort> port = master->output ()->audio (i);
			if (!port) {
				continue;
			}
			ARDOUR::ExportChannelPtr ch (new ARDOUR::PortExportChannel ());
			static_cast<ARDOUR::PortExportChannel*> (ch.get ())->add_port (port);
			state->config->register_channel (ch);
		}
		if (state->config->get_n_chans () == 0) {
			err_out = "Master bus output ports are not available.";
			return false;
		}
		state->config->set_name (master->name ());
	}

	std::shared_ptr<ARDOUR::ExportHandler> handler = s.get_export_handler ();
	auto ts = mgr.get_timespans ();
	if (ts.empty ()) {
		err_out = "Export setup failed (no timespan state).";
		return false;
	}
	if (ts.front ()->timespans->empty ()) {
		ts.front ()->timespans->push_back (handler->add_timespan ());
	}
	const std::string base_name = PBD::basename_nosuffix (item.requested_path);
	ARDOUR::ExportTimespanPtr span = ts.front ()->timespans->front ();
	span->set_name (base_name);
	span->set_realtime (false);
	span->set_range (job->start, job->end);

	auto fms = mgr.get_formats ();
	auto fns = mgr.get_filenames ();
	if (fms.empty () || fns.empty ()) {
		err_out = "Export setup failed (no format or filename).";
		return false;
	}
	for (auto const& fm : fms) {
		std::shared_ptr<ARDOUR::ExportFormatSpecification> f = fm->format;
		f->set_sample_format (job->bit_depth == 16 ? ARDOUR::ExportFormatBase::SF_16
		                      : job->bit_depth == 24 ? ARDOUR::ExportFormatBase::SF_24
		                                             : ARDOUR::ExportFormatBase::SF_Float);
		f->set_dither_type (job->dither_type);
		f->set_sample_rate (job->sample_rate);
		if (job->sample_rate != ARDOUR::ExportFormatBase::SR_Session) {
			f->set_src_quality (ARDOUR::ExportFormatBase::SRC_SincBest);
		}
		f->set_normalize (false);
		f->set_normalize_loudness (false);
		f->set_analyse (true);
		f->set_tag (false);
	}
	for (auto const& fn : fns) {
		fn->filename->set_folder (job->folder);
		fn->filename->set_timespan (span);
		fn->filename->set_channel_config (state->config);
		fn->filename->include_channel_config = false;
	}
	item.produced_path = fns.front ()->filename->get_path (fms.front ()->format);

	mgr.prepare_for_export ();
	try {
		if (0 != handler->do_export ()) {
			err_out = "The engine refused to start the stem export.";
			return false;
		}
	} catch (std::exception& e) {
		err_out = std::string ("Stem export initialization failed: ") + e.what ();
		return false;
	}

	{
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		job->manager = mgr_ptr;
		item.state   = "running";
	}
	return true;
}

static std::string
hx_stems_sanitize_name (const std::string& raw)
{
	std::string out;
	out.reserve (raw.size ());
	for (char c : raw) {
		if (c == '/' || c == '\\' || c == ':' || c == '\0') {
			out.push_back ('_');
		} else {
			out.push_back (c);
		}
	}
	return out.empty () ? std::string ("stem") : out;
}

static std::string
hx_stems_format_filename (const std::string& pattern, const std::string& track_name, size_t index, const std::string& tap)
{
	std::string res = pattern;
	const std::string safe_name = hx_stems_sanitize_name (track_name);
	char idx_buf[16];
	snprintf (idx_buf, sizeof (idx_buf), "%02zu", index + 1);
	auto replace_all = [] (std::string& s, const std::string& from, const std::string& to) {
		size_t pos = 0;
		while ((pos = s.find (from, pos)) != std::string::npos) {
			s.replace (pos, from.size (), to);
			pos += to.size ();
		}
	};
	replace_all (res, "{name}", safe_name);
	replace_all (res, "{index}", idx_buf);
	replace_all (res, "{tap}", tap);
	if (res.size () < 4 || lower_ascii (res.substr (res.size () - 4)) != ".wav") {
		res += ".wav";
	}
	return res;
}

static bool
hx_stems_parse_sample_rate (int sr, ARDOUR::ExportFormatBase::SampleRate& out)
{
	switch (sr) {
		case 0:      out = ARDOUR::ExportFormatBase::SR_Session; return true;
		case 8000:   out = ARDOUR::ExportFormatBase::SR_8; return true;
		case 22050:  out = ARDOUR::ExportFormatBase::SR_22_05; return true;
		case 24000:  out = ARDOUR::ExportFormatBase::SR_24; return true;
		case 44100:  out = ARDOUR::ExportFormatBase::SR_44_1; return true;
		case 48000:  out = ARDOUR::ExportFormatBase::SR_48; return true;
		case 88200:  out = ARDOUR::ExportFormatBase::SR_88_2; return true;
		case 96000:  out = ARDOUR::ExportFormatBase::SR_96; return true;
		case 176400: out = ARDOUR::ExportFormatBase::SR_176_4; return true;
		case 192000: out = ARDOUR::ExportFormatBase::SR_192; return true;
		default:     return false;
	}
}

static std::string
hx_stems_export (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "tracks", "tap", "folder", "name_pattern", "namePattern", "name",
	                              "bit_depth", "bitDepth", "sample_rate", "sampleRate", "dither",
	                              "tail_seconds", "tailSeconds", "range", "start_samples", "startSamples",
	                              "end_samples", "endSamples", "include_master_chain", "includeMasterChain",
	                              "wait_ms", "waitMs" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad + ".");
	}

	if (session.transport_rolling ()) {
		return jsonrpc_error (id, -32003, "Stop the transport before exporting stems.");
	}

	const std::string tap = hx_arg_string (root, { "tap" }).value_or ("post_fader");
	if (tap != "dry" && tap != "pre_fader" && tap != "post_fader" && tap != "via_master") {
		return jsonrpc_error (id, -32602, "tap must be one of dry, pre_fader, post_fader, or via_master.");
	}

	const std::string folder = hx_arg_string (root, { "folder" }).value_or ("");
	if (folder.empty () || !Glib::path_is_absolute (folder) || !Glib::file_test (folder, Glib::FILE_TEST_IS_DIR)) {
		return jsonrpc_error (id, -32602, "folder must be an existing absolute directory path.");
	}

	std::string pattern = hx_arg_string (root, { "name_pattern", "namePattern", "name" }).value_or ("{name}");
	if (pattern.empty ()) {
		pattern = "{name}";
	}
	if (pattern.find ('/') != std::string::npos || pattern.find ('\\') != std::string::npos || pattern.find ("..") != std::string::npos) {
		return jsonrpc_error (id, -32602, "name_pattern must be a plain file name without folders.");
	}

	std::optional<double> bits_opt, sr_opt, tail_opt, wait_ms;
	if (!hx_arg_number (root, { "bit_depth", "bitDepth" }, bits_opt) ||
	    !hx_arg_number (root, { "sample_rate", "sampleRate" }, sr_opt) ||
	    !hx_arg_number (root, { "tail_seconds", "tailSeconds" }, tail_opt) ||
	    !hx_arg_number (root, { "wait_ms", "waitMs" }, wait_ms)) {
		return jsonrpc_error (id, -32602, "bit_depth, sample_rate, tail_seconds, and wait_ms must be numbers.");
	}
	const int bits = bits_opt ? (int)*bits_opt : 24;
	if (bits != 16 && bits != 24 && bits != 32) {
		return jsonrpc_error (id, -32602, "bit_depth must be 16, 24, or 32.");
	}
	ARDOUR::ExportFormatBase::SampleRate sr_enum = ARDOUR::ExportFormatBase::SR_Session;
	if (sr_opt) {
		if (!std::isfinite (*sr_opt) || !hx_stems_parse_sample_rate ((int)llround (*sr_opt), sr_enum)) {
			return jsonrpc_error (id, -32602, "Unsupported sample_rate; use 44100, 48000, 88200, 96000, 176400, or 192000.");
		}
	}
	const double tail_seconds = tail_opt ? *tail_opt : 0.0;
	if (!std::isfinite (tail_seconds) || tail_seconds < 0.0 || tail_seconds > 120.0) {
		return jsonrpc_error (id, -32602, "tail_seconds must be between 0 and 120.");
	}

	ARDOUR::ExportFormatBase::DitherType dither_type = (bits == 16) ? ARDOUR::ExportFormatBase::D_Shaped : ARDOUR::ExportFormatBase::D_None;
	if (auto args_node = root.get_child_optional ("params.arguments")) {
		if (auto d_node = args_node->get_child_optional ("dither")) {
			const std::string dv = lower_ascii (d_node->get_value<std::string> (""));
			if (dv == "none" || dv == "false" || dv == "off") {
				dither_type = ARDOUR::ExportFormatBase::D_None;
			} else if (dv == "rect" || dv == "rectangular") {
				dither_type = ARDOUR::ExportFormatBase::D_Rect;
			} else if (dv == "tri" || dv == "triangular") {
				dither_type = ARDOUR::ExportFormatBase::D_Tri;
			} else if (dv == "shaped" || dv == "true" || dv == "on") {
				dither_type = ARDOUR::ExportFormatBase::D_Shaped;
			} else {
				return jsonrpc_error (id, -32602, "dither must be none, rect, tri, shaped, true, or false.");
			}
		}
	}

	const bool include_master_chain = hx_arg_bool (root, { "include_master_chain", "includeMasterChain" }, true);

	/* range: either range:{start_samples,end_samples} or top-level start_samples/end_samples or session range */
	std::optional<double> s_opt, e_opt;
	if (auto args_node = root.get_child_optional ("params.arguments")) {
		if (auto rng = args_node->get_child_optional ("range")) {
			auto read_num = [&] (const char* k1, const char* k2, std::optional<double>& dst) -> bool {
				for (const char* k : { k1, k2 }) {
					if (auto c = rng->get_child_optional (k)) {
						try {
							dst = c->get_value<double> ();
							return true;
						} catch (...) {
							return false;
						}
					}
				}
				return true;
			};
			if (!read_num ("start_samples", "startSamples", s_opt) || !read_num ("end_samples", "endSamples", e_opt)) {
				return jsonrpc_error (id, -32602, "range start_samples and end_samples must be numbers.");
			}
		}
	}
	if (!s_opt && !e_opt) {
		if (!hx_arg_number (root, { "start_samples", "startSamples" }, s_opt) ||
		    !hx_arg_number (root, { "end_samples", "endSamples" }, e_opt)) {
			return jsonrpc_error (id, -32602, "start_samples and end_samples must be numbers.");
		}
	}

	samplepos_t start = 0, end = 0;
	if (s_opt || e_opt) {
		if (!s_opt || !e_opt) {
			return jsonrpc_error (id, -32602, "Give both start_samples and end_samples, or neither to use the session range.");
		}
		if (!std::isfinite (*s_opt) || !std::isfinite (*e_opt) || *s_opt < 0 || *e_opt > 4.0e15) {
			return jsonrpc_error (id, -32602, "start_samples and end_samples must be valid sample positions.");
		}
		start = (samplepos_t)llround (*s_opt);
		end   = (samplepos_t)llround (*e_opt);
	} else if (ARDOUR::Location* srl = session.locations ()->session_range_location ()) {
		start = srl->start_sample ();
		end   = srl->end_sample ();
	}
	if (start < 0 || end <= start) {
		return jsonrpc_error (id, -32602, "Nothing to export: set range start_samples/end_samples or give the session a range.");
	}
	const samplecnt_t tail_samples = (samplecnt_t)llround (tail_seconds * (double)session.nominal_sample_rate ());
	end += tail_samples;
	if (end - start > (samplepos_t)std::max<samplecnt_t> (8000, session.nominal_sample_rate ()) * 3600 * 2) {
		return jsonrpc_error (id, -32602, "The export range is longer than 2 hours.");
	}

	/* tracks list */
	std::vector<std::string> track_ids;
	if (auto args_node = root.get_child_optional ("params.arguments")) {
		if (auto tr = args_node->get_child_optional ("tracks")) {
			for (auto const& kv : *tr) {
				const std::string rid = kv.second.get_value<std::string> ("");
				if (!rid.empty ()) {
					track_ids.push_back (rid);
				}
			}
		}
	}
	if (track_ids.empty ()) {
		return jsonrpc_error (id, -32602, "tracks must be a non-empty array of track or bus ids.");
	}

	std::vector<HxStemItem> items;
	std::set<std::string>   seen_paths;
	for (size_t i = 0; i < track_ids.size (); ++i) {
		const std::string& rid = track_ids[i];
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, rid);
		if (!route) {
			return jsonrpc_error (id, -32602, "Unknown track id: " + rid + ".");
		}
		if (route->is_master () || route->is_monitor ()) {
			return jsonrpc_error (id, -32602, "Cannot export the master or monitor bus as a stem; use session_export_mix instead.");
		}
		std::shared_ptr<ARDOUR::MidiTrack> mt = std::dynamic_pointer_cast<ARDOUR::MidiTrack> (route);
		if (mt && !mt->the_instrument ()) {
			return jsonrpc_error (id, -32602, "Cannot export a MIDI track with no instrument: " + route->name () + ".");
		}
		if (route->n_outputs ().n_audio () == 0) {
			return jsonrpc_error (id, -32602, "Track has no audio outputs: " + route->name () + ".");
		}
		const std::string fname = hx_stems_format_filename (pattern, route->name (), i, tap);
		const std::string full  = Glib::build_filename (folder, fname);
		if (Glib::file_test (full, Glib::FILE_TEST_EXISTS)) {
			return jsonrpc_error (id, -32602, "Target file already exists and will not be overwritten: " + full + ".");
		}
		if (!seen_paths.insert (full).second) {
			return jsonrpc_error (id, -32602, "Two stems resolve to the same target file: " + full + ".");
		}
		HxStemItem si;
		si.track_id       = route->id ().to_s ();
		si.track_name     = route->name ();
		si.route          = route;
		si.requested_path = full;
		items.push_back (si);
	}

	{
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		if (hx_export_active) {
			return jsonrpc_error (id, -32003, std::string ("An export is already running: ") + hx_export_active->id + ".");
		}
	}

	if (!hx_settle_queued_changes (session, loop, 10000)) {
		PBD::warning << "MCPHttp: stems_export: queued changes did not settle within 10 s; exporting anyway" << endmsg;
	}

	ARDOUR::Session* sess = &session;
	std::string r = hx_run_on_ui (loop, id, 30000, [sess, loop, id, tap, folder, start, end, bits, sr_enum, dither_type, include_master_chain, items] () -> std::string {
		ARDOUR::Session& s = *sess;
		if (s.get_export_status ()->running ()) {
			return jsonrpc_error (id, -32003, "The session is already exporting.");
		}
		if (tap == "via_master" && !s.master_out ()) {
			return jsonrpc_error (id, -32000, "The session has no master bus.");
		}

		std::shared_ptr<HxExportJob> job (new HxExportJob);
		job->session              = sess;
		job->loop                 = loop;
		job->is_stems             = true;
		job->tap                  = tap;
		job->folder               = folder;
		job->requested_path       = folder;
		job->start                = start;
		job->end                  = end;
		job->bit_depth            = bits;
		job->sample_rate          = sr_enum;
		job->dither_type          = dither_type;
		job->include_master_chain = include_master_chain;
		job->stems                = items;
		job->stem_index           = 0;

		if (tap == "via_master") {
			std::shared_ptr<ARDOUR::RouteList const> rl = s.get_routes ();
			if (rl) {
				for (auto const& r : *rl) {
					if (r && !r->is_master () && !r->is_monitor () && r->solo_control ()) {
						/* self-solo only: soloed () also counts implicit solo from up/downstream routes */
						job->saved_solos.push_back ({ r, r->solo_control ()->self_soloed () });
					}
				}
			}
			if (!include_master_chain && s.master_out ()) {
				s.master_out ()->foreach_processor ([&] (std::weak_ptr<ARDOUR::Processor> wp) {
					std::shared_ptr<ARDOUR::Processor> p = wp.lock ();
					if (p && p->display_to_user () && std::dynamic_pointer_cast<ARDOUR::PluginInsert> (p)) {
						job->saved_master_plugins.push_back ({ p, p->enabled () });
						p->enable (false);
					}
				});
			}
		}

		std::string err;
		if (!hx_stems_start_current_stem (s, job, err)) {
			hx_stems_restore_state (s, *job);
			return jsonrpc_error (id, -32000, err);
		}

		std::lock_guard<std::mutex> lk (hx_export_mutex);
		job->id      = string_compose ("stems-%1", ++hx_export_counter);
		job->state   = "running";
		job->started = std::chrono::steady_clock::now ();
		hx_export_jobs[job->id] = job;
		hx_export_active        = job;
		return hx_result (id, "Stems export started", hx_export_job_json (job));
	});

	if (r.find ("\"error\"") != std::string::npos) {
		return r;
	}
	std::shared_ptr<HxExportJob> job;
	{
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		job = hx_export_active;
	}
	if (!job || !wait_ms || *wait_ms <= 0) {
		return r;
	}
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds ((long long)std::min (*wait_ms, 600000.0));
	while (std::chrono::steady_clock::now () < deadline && !hx_stopping.load ()) {
		hx_export_tick (loop);
		{
			std::lock_guard<std::mutex> lk (hx_export_mutex);
			if (job->state != "running") {
				return hx_result (id, job->state == "done" ? "Stems export finished" : "Stems export failed", hx_export_job_json (job));
			}
		}
		std::this_thread::sleep_for (std::chrono::milliseconds (50));
	}
	std::lock_guard<std::mutex> lk (hx_export_mutex);
	return hx_result (id, "Stems export still running (poll export_status)", hx_export_job_json (job));
}

static bool
dispatch_hx_stems_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "stems/export" || tool_name == "stems_export") {
		response = hx_guarded (id, [&] { return hx_stems_export (session, loop, root, id); });
		return true;
	}
	return false;
}

/* ---- end of the stems_export block ------------------------------------- */

static bool
dispatch_hypnomix_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (dispatch_hypnomix_takes_tool_call (session, loop, tool_name, root, id, response)) { /* takes and comping */
		return true;
	}
	if (tool_name == "session/import_audio") {
		response = hx_session_import_audio (session, loop, root, id);
	} else if (tool_name == "region/get_peaks") {
		response = hx_region_get_peaks (root, id);
	} else if (tool_name == "region/fx_list") {
		response = hx_region_fx_list (root, id);
	} else if (tool_name == "region/fx_add") {
		response = hx_region_fx_add (session, loop, root, id);
	} else if (tool_name == "region/fx_remove") {
		response = hx_region_fx_remove (session, root, id);
	} else if (tool_name == "region/fx_set_enabled") {
		response = hx_region_fx_set_enabled (session, root, id);
	} else if (tool_name == "region/fx_get_description") {
		response = hx_region_fx_get_description (root, id);
	} else if (tool_name == "region/fx_set_parameter") {
		response = hx_region_fx_set_parameter (session, root, id);

	} else if (tool_name == "meters/get") {
		response = hx_meters_get (session, loop, root, id);
	} else if (tool_name == "region/set_fades") {
		response = hx_region_set_fades (session, loop, root, id);
	} else if (tool_name == "region/get_warp") {
		response = hx_region_get_warp (session, loop, root, id);
	} else if (tool_name == "region/set_warp") {
		response = hx_region_set_warp (session, loop, root, id);
	} else if (tool_name == "region/clear_warp") {
		response = hx_region_clear_warp (session, loop, root, id);
	} else if (tool_name == "region/set_envelope") {
		response = hx_region_set_envelope (session, loop, root, id);
	} else if (tool_name == "region/mute") {
		response = hx_region_mute (session, loop, root, id);
	} else if (tool_name == "region/remove") {
		response = hx_region_remove (session, loop, root, id);
	} else if (tool_name == "track/set_color") {
		response = hx_track_set_color (session, loop, root, id);
	} else if (tool_name == "track/reorder") {
		response = hx_track_reorder (session, loop, root, id);
	} else if (tool_name == "track/remove") {
		response = hx_track_remove (session, loop, root, id);
	} else if (tool_name == "session/export_mix") {
		response = hx_session_export_mix (session, loop, root, id);
	} else if (tool_name == "export/status") {
		response = hx_export_status (root, id);
	} else if (tool_name == "session/list_snapshots") {
		response = hx_session_list_snapshots (session, id);
	} else if (tool_name == "session/open_snapshot") {
		response = jsonrpc_error (id, -32601,
		                          "session_open_snapshot is not available: switching snapshots closes and reloads the session, which "
		                          "destroys this MCP server mid-request. Use session_list_snapshots, then open the snapshot from the app "
		                          "(or relaunch Hypnomix with that .ardour file).");
	} else {
		return false;
	}
	return true;
}

/* ------------------------------------------------------------------------
 * Hypnomix (meters branch): the meter stream's address, track_bounce, and the
 * song card. A separate block so it merges apart from the other Hypnomix tools:
 * meters/stream_info, track/bounce, session/get_card, session/set_card.
 * ------------------------------------------------------------------------ */

/* strict arguments: every key must be one the tool's schema names (or its camelCase alias) */
static bool
hx2_unknown_args (const pt::ptree& root, std::initializer_list<const char*> allowed, std::string& bad)
{
	boost::optional<const pt::ptree&> args = root.get_child_optional ("params.arguments");
	if (!args) {
		return false;
	}
	for (auto const& kv : *args) {
		bool ok = false;
		for (const char* a : allowed) {
			if (kv.first == a) {
				ok = true;
			}
		}
		if (!ok) {
			bad = kv.first;
			return true;
		}
	}
	return false;
}

static std::string
hx2_meters_stream_info (const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, {}, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	ArdourSurface::HxMetersInfo i = ArdourSurface::hx_meters_info ();
	std::ostringstream          st;
	st << "{\"running\":" << (i.running ? "true" : "false");
	if (i.running) {
		st << ",\"url\":\"ws://127.0.0.1:" << i.port << "/meters?token=" << i.token << "\""
		   << ",\"port\":" << i.port << ",\"path\":\"/meters\",\"token\":\"" << i.token << "\"";
	} else {
		st << ",\"url\":null,\"port\":null,\"path\":\"/meters\",\"token\":null";
	}
	st << ",\"rateHz\":" << i.rate_hz << ",\"blockMs\":" << i.block_ms << ",\"frames\":" << i.frames
	   << ",\"clients\":" << i.clients << ",\"routesMeasured\":" << i.taps << ",\"droppedFrames\":" << i.dropped;
	char b[64];
	snprintf (b, sizeof (b), ",\"cpuPercent\":%.3f,\"tickMs\":%.4f", i.cpu_percent, i.tick_ms_avg);
	st << b;
	if (!i.error.empty ()) {
		st << ",\"error\":\"" << json_escape (i.error) << "\"";
	}
	st << "}";
	return hx_result (id, i.running ? "Meter stream: connect a WebSocket to the url" : "The meter stream is not running", st.str ());
}

static bool
hx2_device_index_arg (const pt::ptree& root, int& out)
{
	std::optional<double> v;
	if (!hx_arg_number (root, { "device", "device_index", "deviceIndex", "plugin_index", "pluginIndex" }, v) || !v || *v < 0 || std::floor (*v) != *v || *v > 100000) {
		return false;
	}
	out = (int)*v;
	return true;
}

static std::string
hx2_device_watch (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "route", "route_id", "routeId", "track_id", "trackId", "device", "device_index", "deviceIndex", "plugin_index", "pluginIndex", "kinds" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string rid = hx_arg_string (root, { "route", "route_id", "routeId", "track_id", "trackId" }).value_or ("");
	int               dev = -1;
	if (!hx2_device_index_arg (root, dev)) {
		return jsonrpc_error (id, -32602, "device must be a whole number >= 0");
	}
	std::shared_ptr<ARDOUR::Route>        route;
	std::string                           err;
	std::shared_ptr<ARDOUR::PluginInsert> pi = hxg_plugin (session, rid, dev, route, err);
	if (!pi || !route) {
		return jsonrpc_error (id, -32000, err.empty () ? "Device not found" : err);
	}

	bool want_spectrum = false;
	bool want_dynamics = false;
	if (auto args = root.get_child_optional ("params.arguments")) {
		if (auto kch = args->get_child_optional ("kinds")) {
			for (auto const& kv : *kch) {
				const std::string k = kv.second.get_value<std::string> ();
				if (k == "spectrum") {
					want_spectrum = true;
				} else if (k == "dynamics") {
					want_dynamics = true;
				} else {
					return jsonrpc_error (id, -32602, "Unknown kind: " + k + " (expected spectrum or dynamics)");
				}
			}
		}
	}
	if (!want_spectrum && !want_dynamics) {
		return jsonrpc_error (id, -32602, "kinds must include spectrum and/or dynamics");
	}

	ArdourSurface::HxDeviceWatchResult r = ArdourSurface::hx_device_watch (route->id ().to_s (), dev, pi, want_spectrum, want_dynamics);
	if (!r.ok) {
		return jsonrpc_error (id, -32000, r.error.empty () ? "Could not watch device" : r.error);
	}
	std::ostringstream st;
	st << "{\"ok\":true,\"watching\":" << r.watching << "}";
	return hx_result (id, "Watching device", st.str ());
}

static std::string
hx2_device_unwatch (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "route", "route_id", "routeId", "track_id", "trackId", "device", "device_index", "deviceIndex", "plugin_index", "pluginIndex" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string rid = hx_arg_string (root, { "route", "route_id", "routeId", "track_id", "trackId" }).value_or ("");
	int               dev = -1;
	if (!hx2_device_index_arg (root, dev)) {
		return jsonrpc_error (id, -32602, "device must be a whole number >= 0");
	}
	std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, rid);
	const std::string              key_rid = route ? route->id ().to_s () : rid;
	ArdourSurface::HxDeviceWatchResult r = ArdourSurface::hx_device_unwatch (key_rid, dev);
	if (!r.ok) {
		return jsonrpc_error (id, -32000, r.error.empty () ? "Could not unwatch device" : r.error);
	}
	std::ostringstream st;
	st << "{\"ok\":true,\"watching\":" << r.watching << "}";
	return hx_result (id, "Unwatched device", st.str ());
}

static double
aeq_calc_peq (double gdb, double f0, double bw, double sr, double omega)
{
	if (fabs (gdb) < 1e-6) {
		return 1.0;
	}
	const double q  = pow (2.0, 0.5 * bw) / (pow (2.0, bw) - 1.0);
	const double A  = pow (10.0, gdb / 40.0);
	const double g  = tan (M_PI * (f0 / sr));
	const double k  = 1.0 / q; /* matches a-eq.c: self->v_filter[i].k * A where v_filter[i].k = 1/(q*A) */
	const double m1 = k * (A * A - 1.0) / A;

	const std::complex<double> j (0.0, 1.0);
	const std::complex<double> z   = std::exp (j * omega);
	const std::complex<double> zz  = std::exp (2.0 * j * omega);
	const std::complex<double> zm  = z - 1.0;
	const std::complex<double> zp  = z + 1.0;
	const std::complex<double> zzm = zz - 1.0;

	const std::complex<double> H = (g * k * zzm + A * (g * zp * (m1 * zm) + (zm * zm + g * g * zp * zp)))
	                               / (g * k * zzm + A * (zm * zm + g * g * zp * zp));
	return std::abs (H);
}

static double
aeq_calc_lowshelf (double gdb, double f0, double sr, double omega)
{
	if (fabs (gdb) < 1e-6) {
		return 1.0;
	}
	const double A  = pow (10.0, gdb / 40.0);
	const double g  = tan (M_PI * (f0 / sr));
	const double k  = 1.0 / 0.7071068;
	const double m0 = 1.0;
	const double m1 = k * (A - 1.0);
	const double m2 = A * A - 1.0;

	const std::complex<double> j (0.0, 1.0);
	const std::complex<double> z   = std::exp (j * omega);
	const std::complex<double> zz  = std::exp (2.0 * j * omega);
	const std::complex<double> zm  = z - 1.0;
	const std::complex<double> zp  = z + 1.0;
	const std::complex<double> zzm = zz - 1.0;

	const std::complex<double> H = (A * m0 * zm * zm + g * g * (m0 + m2) * zp * zp + sqrt (A) * g * (k * m0 + m1) * zzm)
	                               / (A * zm * zm + g * g * zp * zp + sqrt (A) * g * k * zzm);
	return std::abs (H);
}

static double
aeq_calc_highshelf (double gdb, double f0, double sr, double omega)
{
	if (fabs (gdb) < 1e-6) {
		return 1.0;
	}
	const double A  = pow (10.0, gdb / 40.0);
	const double g  = tan (M_PI * (f0 / sr));
	const double k  = 1.0 / 0.7071068;
	const double m0 = A * A;
	const double m1 = k * (1.0 - A) * A;
	const double m2 = 1.0 - A * A;

	const std::complex<double> j (0.0, 1.0);
	const std::complex<double> z   = std::exp (j * omega);
	const std::complex<double> zz  = std::exp (2.0 * j * omega);
	const std::complex<double> zm  = z - 1.0;
	const std::complex<double> zp  = z + 1.0;
	const std::complex<double> zzm = zz - 1.0;

	const std::complex<double> H = (sqrt (A) * g * zp * (m1 * zm + sqrt (A) * g * m2 * zp) + m0 * (zm * zm + A * g * g * zp * zp + sqrt (A) * g * k * zzm))
	                               / (zm * zm + A * g * g * zp * zp + sqrt (A) * g * k * zzm);
	return std::abs (H);
}

static double
aeq_calc_cut (bool highpass, bool on, double freq, double slope_db, double sr, double omega)
{
	if (!on) {
		return 1.0;
	}
	const double hi    = 0.45 * sr;
	const double f0    = std::max (10.0, std::min (hi, freq));
	const int    order = slope_db < 18.0 ? 2 : (slope_db < 36.0 ? 4 : 8);
	const double g     = tan (M_PI * (f0 / sr));
	const double w     = tan (0.5 * omega) / g;
	double       mag   = 1.0;
	for (int j = 0; j < order / 2; ++j) {
		const double q   = 1.0 / (2.0 * cos ((2.0 * j + 1.0) * M_PI / (2.0 * order)));
		const double k   = 1.0 / q;
		const double re  = 1.0 - w * w;
		const double im  = k * w;
		const double den = sqrt (re * re + im * im);
		mag *= highpass ? (w * w) / den : 1.0 / den;
	}
	return mag;
}

static std::string
hx2_device_response (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "route", "route_id", "routeId", "track_id", "trackId", "device", "device_index", "deviceIndex", "plugin_index", "pluginIndex" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string rid = hx_arg_string (root, { "route", "route_id", "routeId", "track_id", "trackId" }).value_or ("");
	int               dev = -1;
	if (!hx2_device_index_arg (root, dev)) {
		return jsonrpc_error (id, -32602, "device must be a whole number >= 0");
	}
	std::shared_ptr<ARDOUR::Route>        route;
	std::string                           err;
	std::shared_ptr<ARDOUR::PluginInsert> pi = hxg_plugin (session, rid, dev, route, err);
	if (!pi || !route) {
		return jsonrpc_error (id, -32000, err.empty () ? "Device not found" : err);
	}
	std::shared_ptr<ARDOUR::Plugin> pl = pi->plugin ();
	if (!pl || pl->unique_id () != "urn:ardour:a-eq") {
		return jsonrpc_error (id, -32000, "no response");
	}

	auto pval = [&] (uint32_t port_idx, double def) -> double {
		if (port_idx >= pl->parameter_count ()) {
			return def;
		}
		float v = pl->get_parameter (port_idx);
		return std::isfinite (v) ? (double)v : def;
	};

	const double sr      = std::max (8000.0, (double)session.nominal_sample_rate ());
	const bool   enabled = pi->enabled () && (pval (23, 1.0) > 0.0);

	const double freql   = pval (0, 80.0);
	const double gainl   = (enabled && pval (17, 1.0) > 0.0) ? pval (1, 0.0) : 0.0;
	const double freq[4] = { pval (2, 160.0), pval (5, 400.0), pval (8, 1250.0), pval (11, 2500.0) };
	const double gain[4] = {
		(enabled && pval (18, 1.0) > 0.0) ? pval (3, 0.0) : 0.0,
		(enabled && pval (19, 1.0) > 0.0) ? pval (6, 0.0) : 0.0,
		(enabled && pval (20, 1.0) > 0.0) ? pval (9, 0.0) : 0.0,
		(enabled && pval (21, 1.0) > 0.0) ? pval (12, 0.0) : 0.0
	};
	const double bw[4]   = { pval (4, 1.0), pval (7, 1.0), pval (10, 1.0), pval (13, 1.0) };
	const double freqh   = pval (14, 8000.0);
	const double gainh   = (enabled && pval (22, 1.0) > 0.0) ? pval (15, 0.0) : 0.0;
	const double master  = enabled ? pval (16, 0.0) : 0.0;
	const bool   hp_on   = enabled && (pval (26, 0.0) > 0.0);
	const double hp_freq = pval (27, 80.0);
	const double hp_slp  = pval (28, 12.0);
	const bool   lp_on   = enabled && (pval (29, 0.0) > 0.0);
	const double lp_freq = pval (30, 16000.0);
	const double lp_slp  = pval (31, 12.0);

	std::ostringstream st;
	st << "{\"freqs\":[";
	double freqs[64];
	double dbs[64];
	for (int i = 0; i < 64; ++i) {
		freqs[i] = 20.0 * pow (1000.0, (double)i / 63.0);
		if (!enabled) {
			dbs[i] = 0.0;
		} else {
			const double omega = freqs[i] * 2.0 * M_PI / sr;
			double       mag   = 1.0;
			mag *= aeq_calc_lowshelf (gainl, freql, sr, omega);
			for (int b = 0; b < 4; ++b) {
				mag *= aeq_calc_peq (gain[b], freq[b], bw[b], sr, omega);
			}
			mag *= aeq_calc_highshelf (gainh, freqh, sr, omega);
			mag *= aeq_calc_cut (true, hp_on, hp_freq, hp_slp, sr, omega);
			mag *= aeq_calc_cut (false, lp_on, lp_freq, lp_slp, sr, omega);
			const double db = (mag > 1e-6 ? 20.0 * log10 (mag) : -120.0) + master;
			dbs[i]          = std::max (-120.0, db);
		}
		char b[32];
		snprintf (b, sizeof (b), "%s%.2f", i ? "," : "", freqs[i]);
		st << b;
	}
	st << "],\"db\":[";
	for (int i = 0; i < 64; ++i) {
		char b[32];
		snprintf (b, sizeof (b), "%s%.2f", i ? "," : "", dbs[i]);
		st << b;
	}
	st << "]}";
	return hx_result (id, "Device frequency response", st.str ());
}

/* ---- track/bounce: one track through its own chain (its output ports, post-fader and pan) ---- */

static std::string
hx2_track_bounce (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId", "path", "start_samples", "startSamples", "end_samples", "endSamples", "bit_depth", "bitDepth", "wait_ms", "waitMs" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string rid = hx_arg_string (root, { "track_id", "trackId" }).value_or ("");
	if (rid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, rid);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}
	if (route->is_master () || route->is_monitor ()) {
		return jsonrpc_error (id, -32602, "Bounce a track or bus; for the master use session_export_mix");
	}
	const std::string path = hx_arg_string (root, { "path" }).value_or ("");
	if (path.empty () || !Glib::path_is_absolute (path) || path.size () < 5 || lower_ascii (path.substr (path.size () - 4)) != ".wav") {
		return jsonrpc_error (id, -32602, "path must be an absolute file path ending in .wav");
	}
	const std::string folder = Glib::path_get_dirname (path);
	if (!Glib::file_test (folder, Glib::FILE_TEST_IS_DIR)) {
		return jsonrpc_error (id, -32602, std::string ("Folder does not exist: ") + folder);
	}
	std::optional<double> s_opt, e_opt, bits_opt, wait_ms;
	if (!hx_arg_number (root, { "start_samples", "startSamples" }, s_opt) || !hx_arg_number (root, { "end_samples", "endSamples" }, e_opt) || !hx_arg_number (root, { "bit_depth", "bitDepth" }, bits_opt) || !hx_arg_number (root, { "wait_ms", "waitMs" }, wait_ms)) {
		return jsonrpc_error (id, -32602, "start_samples, end_samples, bit_depth and wait_ms must be numbers");
	}
	if (bits_opt && *bits_opt != 16 && *bits_opt != 24 && *bits_opt != 32) {
		return jsonrpc_error (id, -32602, "bit_depth must be 16, 24 or 32 (32 = float)");
	}
	const int bits = bits_opt ? (int)*bits_opt : 24;
	samplepos_t start = 0, end = 0;
	if (s_opt || e_opt) {
		if (!s_opt || !e_opt) {
			return jsonrpc_error (id, -32602, "Give both start_samples and end_samples, or neither (session range)");
		}
		/* a huge end (1e300, or past what a sample position holds) must not start a bounce that never ends */
		if (!std::isfinite (*s_opt) || !std::isfinite (*e_opt) || *s_opt < 0 || *e_opt > 4.0e15) {
			return jsonrpc_error (id, -32602, "start_samples and end_samples must be sample positions (0 or more)");
		}
		start = (samplepos_t)llround (*s_opt);
		end   = (samplepos_t)llround (*e_opt);
	} else if (ARDOUR::Location* srl = session.locations ()->session_range_location ()) {
		start = srl->start_sample ();
		end   = srl->end_sample ();
	}
	if (start < 0 || end <= start) {
		return jsonrpc_error (id, -32602, "Nothing to bounce: set start_samples/end_samples (end > start), or give the session a range");
	}
	if (end - start > (samplepos_t)std::max<samplecnt_t> (8000, session.nominal_sample_rate ()) * 3600 * 2) {
		return jsonrpc_error (id, -32602, "The range is longer than 2 hours: give a shorter start_samples/end_samples");
	}
	{
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		if (hx_export_active) {
			return jsonrpc_error (id, -32003, std::string ("An export is already running: ") + hx_export_active->id);
		}
	}
	if (!hx_settle_queued_changes (session, loop, 10000)) {
		PBD::warning << "MCPHttp: track_bounce: queued changes did not settle within 10 s; bouncing anyway" << endmsg;
	}

	ARDOUR::Session*  sess = &session;
	const std::string name = PBD::basename_nosuffix (path);
	std::string       r = hx_run_on_ui (loop, id, 30000, [sess, route, id, path, folder, name, start, end, bits] () -> std::string {
		ARDOUR::Session& s = *sess;
		if (s.get_export_status ()->running ()) {
			return jsonrpc_error (id, -32003, "The session is already exporting");
		}
		const uint32_t n_audio = route->n_outputs ().n_audio ();
		if (n_audio == 0) {
			return jsonrpc_error (id, -32000, "The track has no audio outputs");
		}

		std::shared_ptr<HxExportJob> job (new HxExportJob);
		job->session        = sess;
		job->requested_path = path;
		job->start          = start;
		job->end            = end;
		job->manager.reset (new ARDOUR::ExportProfileManager (s, ARDOUR::ExportProfileManager::RangeExport));

		ARDOUR::ExportProfileManager& mgr = *job->manager;
		ARDOUR::ExportPresetPtr       wav;
		for (auto const& p : mgr.get_presets ()) {
			if (p->id ().to_s () == "75969a1c-3133-4694-864b-a1fa50e43348") { /* share/export/wav.preset */
				wav = p;
			}
		}
		if (!wav) {
			return jsonrpc_error (id, -32000, "The WAV export preset (wav.preset) is not installed");
		}
		mgr.load_preset (wav);

		/* the channels: the track's own output ports (what it sends on, after its plug-ins, fader and pan),
		 * as the export dialog's "track output" stem export does */
		mgr.clear_channel_configs ();
		ARDOUR::ExportProfileManager::ChannelConfigStatePtr state = mgr.add_channel_config ();
		for (uint32_t i = 0; i < n_audio; ++i) {
			std::shared_ptr<ARDOUR::AudioPort> port = route->output ()->audio (i);
			if (!port) {
				continue;
			}
			ARDOUR::ExportChannelPtr channel (new ARDOUR::PortExportChannel ());
			static_cast<ARDOUR::PortExportChannel*> (channel.get ())->add_port (port);
			state->config->register_channel (channel);
		}
		if (state->config->get_n_chans () == 0) {
			return jsonrpc_error (id, -32000, "The track's output ports are not available");
		}
		state->config->set_name (route->name ());

		std::shared_ptr<ARDOUR::ExportHandler> handler = s.get_export_handler ();
		auto ts = mgr.get_timespans ();
		if (ts.empty ()) {
			return jsonrpc_error (id, -32000, "Export setup failed (no timespan state)");
		}
		if (ts.front ()->timespans->empty ()) {
			ts.front ()->timespans->push_back (handler->add_timespan ());
		}
		ARDOUR::ExportTimespanPtr span = ts.front ()->timespans->front ();
		span->set_name (name);
		span->set_realtime (false);
		span->set_range (start, end);

		auto fms = mgr.get_formats ();
		auto fns = mgr.get_filenames ();
		if (fms.empty () || fns.empty ()) {
			return jsonrpc_error (id, -32000, "Export setup failed (no format or filename)");
		}
		for (auto const& fm : fms) {
			std::shared_ptr<ARDOUR::ExportFormatSpecification> f = fm->format;
			f->set_sample_format (bits == 16 ? ARDOUR::ExportFormatBase::SF_16 : bits == 24 ? ARDOUR::ExportFormatBase::SF_24 : ARDOUR::ExportFormatBase::SF_Float);
			f->set_dither_type (bits == 16 ? ARDOUR::ExportFormatBase::D_Shaped : ARDOUR::ExportFormatBase::D_None);
			f->set_normalize (false);
			f->set_normalize_loudness (false);
			f->set_analyse (true);
			f->set_tag (false);
		}
		for (auto const& fn : fns) {
			fn->filename->set_folder (folder);
			fn->filename->set_timespan (span);
			fn->filename->set_channel_config (state->config);
			fn->filename->include_channel_config = false;
		}
		job->produced_path = fns.front ()->filename->get_path (fms.front ()->format);

		mgr.prepare_for_export ();
		try {
			if (0 != handler->do_export ()) {
				return jsonrpc_error (id, -32000, "The engine refused to start the bounce (is the audio engine running?)");
			}
		} catch (std::exception& e) {
			return jsonrpc_error (id, -32000, std::string ("Bounce initialization failed: ") + e.what ());
		}

		std::lock_guard<std::mutex> lk (hx_export_mutex);
		job->id      = string_compose ("bounce-%1", ++hx_export_counter);
		job->state   = "running";
		job->started = std::chrono::steady_clock::now ();
		hx_export_jobs[job->id] = job;
		hx_export_active        = job;
		return hx_result (id, "Bounce started", hx_export_job_json (job));
	});

	if (r.find ("\"error\"") != std::string::npos) {
		return r;
	}
	std::shared_ptr<HxExportJob> job;
	{
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		job = hx_export_active;
	}
	auto with_track = [&] (const std::string& text, const std::string& js) {
		std::ostringstream st;
		st << js.substr (0, js.size () - 1) << ",\"trackId\":\"" << json_escape (route->id ().to_s ()) << "\",\"trackName\":\"" << json_escape (route->name ()) << "\""
		   << ",\"source\":\"track output (after its plug-ins, fader and pan; not its sends)\""
		   << ",\"muted\":" << (route->muted () ? "true" : "false")
		   << ",\"silencedBySolo\":" << (route->muted_by_others_soloing () ? "true" : "false") << "}"; /* another track soloed: it bounces silent too */
		return hx_result (id, text, st.str ());
	};
	if (!job) {
		return r;
	}
	if (!wait_ms || *wait_ms <= 0) {
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		return with_track ("Bounce started (poll export_status)", hx_export_job_json (job));
	}
	const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds ((long long)std::min (*wait_ms, 600000.0));
	while (std::chrono::steady_clock::now () < deadline && !hx_stopping.load ()) {
		hx_export_tick (loop);
		{
			std::lock_guard<std::mutex> lk (hx_export_mutex);
			if (job->state != "running") {
				return with_track (job->state == "done" ? "Bounce finished" : "Bounce failed", hx_export_job_json (job));
			}
		}
		std::this_thread::sleep_for (std::chrono::milliseconds (50));
	}
	std::lock_guard<std::mutex> lk (hx_export_mutex);
	return with_track ("Bounce still running (poll export_status)", hx_export_job_json (job));
}

/* ---- session/get_card, session/set_card: the song card in the session's extra XML ---- */

static const char* const HX2_CARD = "HypnomixCard";

static std::string
hx2_card_json (ARDOUR::Session& s)
{
	XMLNode* n = s.extra_xml (HX2_CARD);
	if (!n) {
		return "null";
	}
	std::ostringstream st;
	std::string        v;
	st << "{";
	bool first = true;
	auto str   = [&] (const char* prop, const char* key) {
		if (n->get_property (prop, v)) {
			st << (first ? "" : ",") << "\"" << key << "\":\"" << json_escape (v) << "\"";
			first = false;
		}
	};
	auto number = [&] (const char* prop, const char* key) {
		double d;
		if (n->get_property (prop, d) && std::isfinite (d)) {
			char b[48];
			snprintf (b, sizeof (b), "%s\"%s\":%.6g", first ? "" : ",", key, d);
			st << b;
			first = false;
		}
	};
	str ("key", "key");
	number ("tempo", "tempo");
	str ("genre", "genre");
	number ("target-lufs", "targetLufs");
	number ("ceiling-dbtp", "ceilingDbtp");
	if (XMLNode* notes = n->child ("Notes")) {
		st << (first ? "" : ",") << "\"notes\":\"" << json_escape (notes->child_content ()) << "\"";
		first = false;
	}
	str ("updated", "updated");
	st << "}";
	return st.str ();
}

static std::string
hx2_session_get_card (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, {}, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, id] () -> std::string {
		const std::string c = hx2_card_json (*sess);
		return hx_result (id, c == "null" ? "This session has no song card yet" : "Song card", std::string ("{\"card\":") + c + "}");
	});
}

static std::string
hx2_session_set_card (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "key", "tempo", "notes", "genre", "target_lufs", "targetLufs", "ceiling_dbtp", "ceilingDbtp", "clear" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	/* a field given as null removes it; a field left out keeps its value; clear:true starts from an empty card */
	auto is_null = [&] (std::initializer_list<const char*> keys) {
		const pt::ptree* n = hx_arg_node (root, keys);
		return n && n->empty () && n->data () == "null";
	};
	struct Text { const char* prop; std::initializer_list<const char*> keys; size_t max; };
	std::vector<std::pair<std::string, std::optional<std::string>>> texts; /* prop -> value (nullopt: remove) */
	for (auto const& t : { Text { "key", { "key" }, 40 }, Text { "genre", { "genre" }, 80 }, Text { "notes", { "notes" }, 20000 } }) {
		const pt::ptree* n = hx_arg_node (root, t.keys);
		if (!n) {
			continue;
		}
		if (is_null (t.keys)) {
			texts.push_back ({ t.prop, std::nullopt });
			continue;
		}
		if (!n->empty ()) {
			return jsonrpc_error (id, -32602, std::string (t.prop) + " must be a string");
		}
		if (n->data ().size () > t.max) {
			return jsonrpc_error (id, -32602, string_compose ("%1 is longer than %2 characters", t.prop, t.max));
		}
		texts.push_back ({ t.prop, n->data () });
	}
	struct Num { const char* prop; std::initializer_list<const char*> keys; double lo, hi; };
	std::vector<std::pair<std::string, std::optional<double>>> nums;
	for (auto const& t : { Num { "tempo", { "tempo" }, 20, 999 }, Num { "target-lufs", { "target_lufs", "targetLufs" }, -40, 0 }, Num { "ceiling-dbtp", { "ceiling_dbtp", "ceilingDbtp" }, -12, 0 } }) {
		if (!hx_arg_node (root, t.keys)) {
			continue;
		}
		if (is_null (t.keys)) {
			nums.push_back ({ t.prop, std::nullopt });
			continue;
		}
		std::optional<double> v;
		if (!hx_arg_number (root, t.keys, v) || !v) {
			return jsonrpc_error (id, -32602, std::string (t.prop) + " must be a number");
		}
		if (*v < t.lo || *v > t.hi) {
			return jsonrpc_error (id, -32602, string_compose ("%1 must be between %2 and %3", t.prop, t.lo, t.hi));
		}
		nums.push_back ({ t.prop, v });
	}
	const bool clear = hx_arg_bool (root, { "clear" }, false);
	if (texts.empty () && nums.empty () && !clear) {
		return jsonrpc_error (id, -32602, "Nothing to set: give key, tempo, notes, genre, target_lufs, ceiling_dbtp, or clear");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, id, texts, nums, clear] () -> std::string {
		ARDOUR::Session& s = *sess;
		XMLNode*         old = clear ? 0 : s.extra_xml (HX2_CARD);
		XMLNode*         n   = old ? new XMLNode (*old) : new XMLNode (HX2_CARD);
		for (auto const& t : texts) {
			if (t.first == "notes") {
				n->remove_nodes_and_delete ("Notes");
				if (t.second && !t.second->empty ()) {
					XMLNode* c = n->add_child ("Notes");
					c->add_content (*t.second);
				}
			} else if (t.second) {
				n->set_property (t.first.c_str (), *t.second);
			} else {
				n->remove_property (t.first);
			}
		}
		for (auto const& t : nums) {
			if (t.second) {
				n->set_property (t.first.c_str (), *t.second);
			} else {
				n->remove_property (t.first);
			}
		}
		char      tb[32];
		time_t    now = time (0);
		struct tm tmv;
		gmtime_r (&now, &tmv);
		strftime (tb, sizeof (tb), "%Y-%m-%dT%H:%M:%SZ", &tmv);
		n->set_property ("updated", std::string (tb));
		s.add_extra_xml (*n); /* takes it; replaces the old card */
		s.set_dirty ();
		return hx_result (id, "Song card set (it is kept when the session is saved: session_save)", std::string ("{\"card\":") + hx2_card_json (s) + ",\"dirty\":true}");
	});
}

static bool
dispatch_hx2_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "meters/stream_info") {
		response = hx_guarded (id, [&] { return hx2_meters_stream_info (root, id); });
	} else if (tool_name == "device/watch" || tool_name == "device_watch") {
		response = hx_guarded (id, [&] { return hx2_device_watch (session, root, id); });
	} else if (tool_name == "device/unwatch" || tool_name == "device_unwatch") {
		response = hx_guarded (id, [&] { return hx2_device_unwatch (session, root, id); });
	} else if (tool_name == "device/response" || tool_name == "device_response") {
		response = hx_guarded (id, [&] { return hx2_device_response (session, root, id); });
	} else if (tool_name == "track/bounce") {
		response = hx_guarded (id, [&] { return hx2_track_bounce (session, loop, root, id); });
	} else if (tool_name == "session/get_card") {
		response = hx_guarded (id, [&] { return hx2_session_get_card (session, loop, root, id); });
	} else if (tool_name == "session/set_card") {
		response = hx_guarded (id, [&] { return hx2_session_set_card (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of the meters branch's block ---------------------------------- */

/* ------------------------------------------------------------------------
 * Hypnomix: cues (Session view clips) and A/B playlists
 * (cue/list, cue/set_clip, cue/set_props, cue/launch, cue/stop, scene/launch,
 *  ab/list, ab/use_playlist).
 *
 * Every track has a TriggerBox (Ardour's cue slots, 16 per track). A clip is
 * loaded into a slot by the TriggerBox worker thread and swapped in by the
 * process thread, so cue_set_clip waits (on this service thread, polling the
 * UI thread) until the slot holds the new clip. Launches go into the box's
 * queue and start on the slot's quantization (a bar by default); launching
 * while the transport is stopped starts it, as in the Cue page. A track with a
 * clip in any slot no longer plays its playlist (Ardour's session option
 * triggerbox-overrides-disk-monitoring), so loops belong on their own track.
 *
 * A/B: a track's other playlists (from playlists_for_track) are the B versions
 * that hypnomix abset writes for clip fixes; ab_use_playlist switches which one
 * the track plays (not an undo step: like the editor's playlist button).
 * ------------------------------------------------------------------------ */

static const char*
hx_trigger_state_name (ARDOUR::Trigger::State s)
{
	switch (s) {
	case ARDOUR::Trigger::Stopped:         return "stopped";
	case ARDOUR::Trigger::WaitingToStart:  return "waiting_to_start";
	case ARDOUR::Trigger::Running:         return "running";
	case ARDOUR::Trigger::WaitingForRetrigger: return "waiting_for_retrigger";
	case ARDOUR::Trigger::WaitingToStop:   return "waiting_to_stop";
	case ARDOUR::Trigger::WaitingToSwitch: return "waiting_to_switch";
	case ARDOUR::Trigger::Stopping:        return "stopping";
	}
	return "unknown";
}

static const char*
hx_launch_style_name (ARDOUR::Trigger::LaunchStyle s)
{
	switch (s) {
	case ARDOUR::Trigger::OneShot:   return "oneshot";
	case ARDOUR::Trigger::ReTrigger: return "retrigger";
	case ARDOUR::Trigger::Gate:      return "gate";
	case ARDOUR::Trigger::Toggle:    return "toggle";
	case ARDOUR::Trigger::Repeat:    return "repeat";
	}
	return "oneshot";
}

static bool
hx_launch_style_from (const std::string& s, ARDOUR::Trigger::LaunchStyle& out)
{
	if (s == "oneshot" || s == "trigger") { out = ARDOUR::Trigger::OneShot; return true; }
	if (s == "retrigger") { out = ARDOUR::Trigger::ReTrigger; return true; }
	if (s == "gate")      { out = ARDOUR::Trigger::Gate; return true; }
	if (s == "toggle")    { out = ARDOUR::Trigger::Toggle; return true; }
	if (s == "repeat")    { out = ARDOUR::Trigger::Repeat; return true; }
	return false;
}

static const char*
hx_follow_name (ARDOUR::FollowAction::Type t)
{
	switch (t) {
	case ARDOUR::FollowAction::None:           return "none";
	case ARDOUR::FollowAction::Stop:           return "stop";
	case ARDOUR::FollowAction::Again:          return "again";
	case ARDOUR::FollowAction::ForwardTrigger: return "next";
	case ARDOUR::FollowAction::ReverseTrigger: return "prev";
	case ARDOUR::FollowAction::FirstTrigger:   return "first";
	case ARDOUR::FollowAction::LastTrigger:    return "last";
	case ARDOUR::FollowAction::JumpTrigger:    return "jump";
	}
	return "none";
}

static bool
hx_follow_from (const std::string& s, ARDOUR::FollowAction::Type& out)
{
	if (s == "none")  { out = ARDOUR::FollowAction::None; return true; }
	if (s == "stop")  { out = ARDOUR::FollowAction::Stop; return true; }
	if (s == "again" || s == "loop") { out = ARDOUR::FollowAction::Again; return true; }
	if (s == "next")  { out = ARDOUR::FollowAction::ForwardTrigger; return true; }
	if (s == "prev")  { out = ARDOUR::FollowAction::ReverseTrigger; return true; }
	if (s == "first") { out = ARDOUR::FollowAction::FirstTrigger; return true; }
	if (s == "last")  { out = ARDOUR::FollowAction::LastTrigger; return true; }
	if (s == "jump")  { out = ARDOUR::FollowAction::JumpTrigger; return true; }
	return false;
}

static const char*
hx_quantize_name (Temporal::BBT_Offset const& q)
{
	const int32_t tpb = (int32_t) Temporal::ticks_per_beat;
	if (q.bars < 0)                               return "none";
	if (q == Temporal::BBT_Offset (8, 0, 0))      return "8bars";
	if (q == Temporal::BBT_Offset (4, 0, 0))      return "4bars";
	if (q == Temporal::BBT_Offset (2, 0, 0))      return "2bars";
	if (q == Temporal::BBT_Offset (1, 0, 0))      return "bar";
	if (q == Temporal::BBT_Offset (0, 2, 0))      return "half";
	if (q == Temporal::BBT_Offset (0, 1, 0))      return "beat";
	if (q == Temporal::BBT_Offset (0, 0, tpb / 2)) return "eighth";
	if (q == Temporal::BBT_Offset (0, 0, tpb / 4)) return "sixteenth";
	return "other";
}

static bool
hx_quantize_from (const std::string& s, Temporal::BBT_Offset& out)
{
	const int32_t tpb = (int32_t) Temporal::ticks_per_beat;
	if (s == "none")      { out = Temporal::BBT_Offset (-1, 0, 0); return true; }
	if (s == "8bars")     { out = Temporal::BBT_Offset (8, 0, 0); return true; }
	if (s == "4bars")     { out = Temporal::BBT_Offset (4, 0, 0); return true; }
	if (s == "2bars")     { out = Temporal::BBT_Offset (2, 0, 0); return true; }
	if (s == "bar")       { out = Temporal::BBT_Offset (1, 0, 0); return true; }
	if (s == "half")      { out = Temporal::BBT_Offset (0, 2, 0); return true; }
	if (s == "beat")      { out = Temporal::BBT_Offset (0, 1, 0); return true; }
	if (s == "eighth")    { out = Temporal::BBT_Offset (0, 0, tpb / 2); return true; }
	if (s == "sixteenth") { out = Temporal::BBT_Offset (0, 0, tpb / 4); return true; }
	return false;
}

static std::shared_ptr<ARDOUR::Track>
hx_cue_track (ARDOUR::Session& session, const pt::ptree& root, std::string& err)
{
	const std::string tid = hx_route_id_arg (root);
	if (tid.empty ()) {
		err = "Missing track_id";
		return std::shared_ptr<ARDOUR::Track> ();
	}
	std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (session, tid));
	if (!t) {
		err = "track_id is not a track in this session (buses have no cue slots)";
		return t;
	}
	if (!t->triggerbox ()) {
		err = "This track has no cue slots";
		return std::shared_ptr<ARDOUR::Track> ();
	}
	return t;
}

/* false (and err) when the slot argument is missing or out of range; reads the box's slot count */
static bool
hx_cue_slot_arg (const pt::ptree& root, std::shared_ptr<ARDOUR::TriggerBox> const& box, const char* key, uint32_t& slot, std::string& err)
{
	std::optional<double> v;
	if (!hx_arg_number (root, { key }, v) || !v) {
		err = std::string ("Missing ") + key + " (an integer from 0)";
		return false;
	}
	const uint32_t n = (uint32_t) ARDOUR::TriggerBox::default_triggers_per_box;
	if (*v < 0 || *v != std::floor (*v) || *v >= n) {
		err = string_compose ("%1 must be an integer from 0 to %2", key, n - 1);
		return false;
	}
	slot = (uint32_t) *v;
	(void) box;
	return true;
}

static std::string
hx_cue_slot_json (ARDOUR::Session& session, ARDOUR::TriggerPtr const& t, bool playing, bool queued = false)
{
	std::ostringstream ss;
	ss << std::setprecision (10);
	std::shared_ptr<ARDOUR::Region> r = t->the_region ();
	const Temporal::BBT_Offset q  = t->quantization ();
	const Temporal::BBT_Offset fl = t->follow_length ();
	ss << "{\"slot\":" << t->index ()
	   << ",\"empty\":" << (r ? "false" : "true")
	   << ",\"name\":\"" << json_escape (r ? t->name () : std::string ()) << "\""
	   << ",\"regionId\":" << (r ? std::string ("\"") + json_escape (r->id ().to_s ()) + "\"" : std::string ("null"))
	   << ",\"state\":\"" << hx_trigger_state_name (t->state ()) << "\""
	   << ",\"playing\":" << (playing ? "true" : "false")
	   << ",\"queued\":" << (queued ? "true" : "false") /* launched, waiting for its quantization (state stays "stopped") */
	   << ",\"launchStyle\":\"" << hx_launch_style_name (t->launch_style ()) << "\""
	   << ",\"quantize\":\"" << hx_quantize_name (q) << "\""
	   << ",\"quantization\":{\"bars\":" << q.bars << ",\"beats\":" << q.beats << ",\"ticks\":" << q.ticks << "}"
	   << ",\"followAction\":\"" << hx_follow_name (t->follow_action0 ().type) << "\""
	   << ",\"followAction2\":\"" << hx_follow_name (t->follow_action1 ().type) << "\""
	   << ",\"followProbability\":" << t->follow_action_probability ()
	   << ",\"followCount\":" << t->follow_count ()
	   << ",\"useFollowLength\":" << (t->use_follow_length () ? "true" : "false")
	   << ",\"followLength\":{\"bars\":" << fl.bars << ",\"beats\":" << fl.beats << ",\"ticks\":" << fl.ticks << "}"
	   << ",\"jumpTargets\":[";
	ARDOUR::FollowAction::Targets const& tg = t->follow_action0 ().targets;
	bool first = true;
	for (size_t i = 0; i < tg.size (); ++i) {
		if (tg.test (i)) {
			ss << (first ? "" : ",") << i;
			first = false;
		}
	}
	ss << "],\"gainDb\":" << hx_db_json (accurate_coefficient_to_dB (t->gain ()))
	   << ",\"stretchable\":" << (t->stretchable () ? "true" : "false")
	   << ",\"cueIsolated\":" << (t->cue_isolated () ? "true" : "false")
	   << ",\"tempo\":" << (r ? t->segment_tempo () : 0.0)
	   << ",\"estimatedTempo\":" << (r ? t->estimated_tempo () : 0.0)
	   << ",\"loopCount\":" << t->loop_count ();
	std::shared_ptr<ARDOUR::AudioTrigger> at = std::dynamic_pointer_cast<ARDOUR::AudioTrigger> (t);
	if (at && r) {
		ss << ",\"beats\":" << at->segment_beatcnt ()
		   << ",\"lengthSamples\":" << at->data_length ()
		   << ",\"lengthSeconds\":" << (double) at->data_length () / session.sample_rate ();
	}
	if (playing) {
		ss << ",\"positionFraction\":" << t->position_as_fraction ();
	}
	ss << "}";
	return ss.str ();
}

static std::string
hx_cue_track_json (ARDOUR::Session& session, std::shared_ptr<ARDOUR::Track> const& tr, bool all_slots)
{
	std::shared_ptr<ARDOUR::TriggerBox> box = tr->triggerbox ();
	ARDOUR::TriggerPtr                   cur = box->currently_playing ();
	ARDOUR::TriggerPtr                   nxt = box->peek_next_trigger (); /* reads the launch queue, never takes from it */
	std::ostringstream ss;
	ss << "{\"trackId\":\"" << json_escape (tr->id ().to_s ()) << "\",\"name\":\"" << json_escape (tr->name ()) << "\""
	   << ",\"dataType\":\"" << (box->data_type () == ARDOUR::DataType::MIDI ? "midi" : "audio") << "\""
	   << ",\"cueVisible\":" << (tr->presentation_info ().trigger_track () ? "true" : "false")
	   << ",\"playingSlot\":" << (cur ? (int) cur->index () : -1)
	   << ",\"queuedSlot\":" << (nxt ? (int) nxt->index () : -1)
	   << ",\"slotCount\":" << ARDOUR::TriggerBox::default_triggers_per_box
	   << ",\"slots\":[";
	bool first = true;
	for (int32_t n = 0; n < ARDOUR::TriggerBox::default_triggers_per_box; ++n) {
		ARDOUR::TriggerPtr t = box->trigger (n);
		if (!t || (!all_slots && !t->the_region ())) {
			continue;
		}
		ss << (first ? "" : ",") << hx_cue_slot_json (session, t, cur && cur.get () == t.get (), nxt && nxt.get () == t.get ());
		first = false;
	}
	ss << "]}";
	return ss.str ();
}

static std::string
hx_cue_list (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string tid       = hx_route_id_arg (root);
	const bool        all_slots = hx_arg_bool (root, { "all_slots", "allSlots" }, false);
	ARDOUR::Session*  sess      = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, tid, all_slots, id] () -> std::string {
		std::vector<std::shared_ptr<ARDOUR::Track> > tracks;
		if (!tid.empty ()) {
			std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (*sess, tid));
			if (!t || !t->triggerbox ()) {
				return jsonrpc_error (id, -32602, "track_id is not a track with cue slots in this session");
			}
			tracks.push_back (t);
		} else {
			for (auto const& r : hx_ordered_routes (*sess)) {
				std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (r);
				if (t && t->triggerbox ()) {
					tracks.push_back (t);
				}
			}
		}
		std::ostringstream ss;
		int clips = 0, playing = 0;
		ss << "{\"rolling\":" << (sess->transport_rolling () ? "true" : "false")
		   << ",\"sample\":" << sess->transport_sample ()
		   << ",\"sampleRate\":" << (long long) sess->sample_rate ()
		   << ",\"scenes\":" << ARDOUR::TriggerBox::default_triggers_per_box
		   << ",\"tracks\":[";
		for (size_t i = 0; i < tracks.size (); ++i) {
			std::shared_ptr<ARDOUR::TriggerBox> box = tracks[i]->triggerbox ();
			for (int32_t n = 0; n < ARDOUR::TriggerBox::default_triggers_per_box; ++n) {
				ARDOUR::TriggerPtr t = box->trigger (n);
				clips += (t && t->the_region ()) ? 1 : 0;
			}
			playing += box->currently_playing () ? 1 : 0;
			ss << (i ? "," : "") << hx_cue_track_json (*sess, tracks[i], all_slots);
		}
		ss << "]}";
		return hx_result (id, string_compose ("%1 track(s), %2 clip(s) in cue slots, %3 playing", tracks.size (), clips, playing), ss.str ());
	});
}

/* the slot's Trigger object changes when a clip is swapped in: wait for that on the service thread */
static bool
hx_cue_wait_swap (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tid, uint32_t slot, const void* old_trigger, bool want_empty, int timeout_ms)
{
	ARDOUR::Session* sess     = &session;
	const auto       deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (timeout_ms);
	while (std::chrono::steady_clock::now () < deadline && !hx_stopping.load ()) {
		std::string r = hx_run_on_ui (loop, "0", 5000, [sess, tid, slot, old_trigger, want_empty] () -> std::string {
			std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (*sess, tid));
			if (!t || !t->triggerbox ()) {
				return "gone";
			}
			ARDOUR::TriggerPtr tr = t->triggerbox ()->trigger (slot);
			if (!tr) {
				return "wait";
			}
			if (want_empty) {
				return tr->the_region () ? "wait" : "done";
			}
			return (tr.get () != old_trigger && tr->the_region ()) ? "done" : "wait";
		});
		if (r == "done") {
			return true;
		}
		if (r == "gone") {
			return false;
		}
		std::this_thread::sleep_for (std::chrono::milliseconds (20));
	}
	return false;
}

struct HxCueProps {
	std::optional<ARDOUR::Trigger::LaunchStyle> launch;
	std::optional<Temporal::BBT_Offset>         quantize;
	std::optional<ARDOUR::FollowAction>         follow0;
	std::optional<ARDOUR::FollowAction>         follow1;
	std::optional<int>                          probability;
	std::optional<uint32_t>                     follow_count;
	std::optional<double>                       follow_bars; /* 0 = off */
	std::optional<double>                       gain_db;
	std::optional<bool>                         stretchable;
	std::optional<bool>                         cue_isolated;
	std::optional<double>                       tempo;
	std::optional<double>                       beats;
	std::optional<std::string>                  name;
	bool                                        any = false;
};

static bool
hx_cue_follow_arg (const pt::ptree& root, const char* key, const char* targets_key, std::optional<ARDOUR::FollowAction>& out, std::string& err)
{
	std::optional<std::string> s = hx_arg_string (root, { key });
	if (!s) {
		if (hx_arg_node (root, { key })) {
			err = std::string (key) + " must be a string";
			return false;
		}
		return true;
	}
	ARDOUR::FollowAction::Type ty;
	if (!hx_follow_from (*s, ty)) {
		err = std::string (key) + " must be one of none, stop, again, next, prev, first, last, jump";
		return false;
	}
	ARDOUR::FollowAction fa (ty);
	if (ty == ARDOUR::FollowAction::JumpTrigger) {
		const pt::ptree* tn = hx_arg_node (root, { targets_key });
		if (!tn || tn->empty ()) {
			err = std::string ("a jump needs ") + targets_key + " (slot numbers to jump to)";
			return false;
		}
		for (pt::ptree::const_iterator i = tn->begin (); i != tn->end (); ++i) {
			char*        end = 0;
			const double v   = std::strtod (i->second.data ().c_str (), &end);
			if (!end || *end != '\0' || v < 0 || v >= ARDOUR::TriggerBox::default_triggers_per_box || v != std::floor (v)) {
				err = std::string (targets_key) + " must hold slot numbers from 0";
				return false;
			}
			fa.targets.set ((size_t) v);
		}
	}
	out = fa;
	return true;
}

static bool
hx_cue_props_parse (const pt::ptree& root, HxCueProps& p, std::string& err)
{
	if (std::optional<std::string> s = hx_arg_string (root, { "launch_style", "launchStyle" })) {
		ARDOUR::Trigger::LaunchStyle ls;
		if (!hx_launch_style_from (*s, ls)) {
			err = "launch_style must be one of oneshot, retrigger, gate, toggle, repeat";
			return false;
		}
		p.launch = ls;
	}
	if (std::optional<std::string> s = hx_arg_string (root, { "quantize" })) {
		Temporal::BBT_Offset q;
		if (!hx_quantize_from (*s, q)) {
			err = "quantize must be one of none, 8bars, 4bars, 2bars, bar, half, beat, eighth, sixteenth";
			return false;
		}
		p.quantize = q;
	}
	if (!hx_cue_follow_arg (root, "follow_action", "jump_targets", p.follow0, err) ||
	    !hx_cue_follow_arg (root, "follow_action2", "jump_targets2", p.follow1, err)) {
		return false;
	}
	std::optional<double> v;
	if (!hx_arg_number (root, { "follow_probability" }, v) || (v && (*v < 0 || *v > 100))) {
		err = "follow_probability must be a number from 0 to 100 (the chance of follow_action2)";
		return false;
	}
	if (v) { p.probability = (int) llround (*v); }
	if (!hx_arg_number (root, { "follow_count" }, v) || (v && (*v < 1 || *v > 128 || *v != std::floor (*v)))) {
		err = "follow_count must be an integer from 1 to 128 (plays before the follow action)";
		return false;
	}
	if (v) { p.follow_count = (uint32_t) *v; }
	if (!hx_arg_number (root, { "follow_length_bars" }, v) || (v && (*v < 0 || *v > 1024 || *v != std::floor (*v)))) {
		err = "follow_length_bars must be an integer from 0 (off: the clip's own length) to 1024";
		return false;
	}
	p.follow_bars = v;
	if (!hx_arg_number (root, { "gain_db" }, v) || (v && (*v < -60 || *v > 12))) {
		err = "gain_db must be a number from -60 to 12";
		return false;
	}
	p.gain_db = v;
	if (!hx_arg_number (root, { "tempo", "bpm" }, v) || (v && (*v < 20 || *v > 400))) {
		err = "tempo must be the clip's own BPM, 20 to 400";
		return false;
	}
	p.tempo = v;
	if (!hx_arg_number (root, { "beats" }, v) || (v && (*v <= 0 || *v > 4096))) {
		err = "beats must be the clip's length in beats, above 0";
		return false;
	}
	p.beats = v;
	if (hx_arg_node (root, { "stretchable" })) { p.stretchable = hx_arg_bool (root, { "stretchable" }, true); }
	if (hx_arg_node (root, { "cue_isolated" })) { p.cue_isolated = hx_arg_bool (root, { "cue_isolated" }, false); }
	if (std::optional<std::string> s = hx_arg_string (root, { "name" })) {
		p.name = *s;
	}
	p.any = p.launch || p.quantize || p.follow0 || p.follow1 || p.probability || p.follow_count || p.follow_bars || p.gain_db ||
	        p.stretchable || p.cue_isolated || p.tempo || p.beats || p.name;
	return true;
}

/* on the UI thread: the setters CAS into the trigger's ui_state, which the process thread picks up */
static void
hx_cue_props_apply (ARDOUR::TriggerPtr const& t, HxCueProps const& p)
{
	if (p.launch)       { t->set_launch_style (*p.launch); }
	if (p.quantize)     { t->set_quantization (*p.quantize); }
	if (p.follow0)      { t->set_follow_action0 (*p.follow0); }
	if (p.follow1)      { t->set_follow_action1 (*p.follow1); }
	if (p.probability)  { t->set_follow_action_probability (*p.probability); }
	if (p.follow_count) { t->set_follow_count (*p.follow_count); }
	if (p.follow_bars) {
		if (*p.follow_bars > 0) {
			t->set_follow_length (Temporal::BBT_Offset ((int32_t) *p.follow_bars, 0, 0));
			t->set_use_follow_length (true);
		} else {
			t->set_use_follow_length (false);
		}
	}
	if (p.gain_db)      { t->set_gain (dB_to_coefficient ((float) *p.gain_db)); }
	if (p.stretchable)  { t->set_stretchable (*p.stretchable); }
	if (p.cue_isolated) { t->set_cue_isolated (*p.cue_isolated); }
	if (p.name)         { t->set_name (*p.name); }
	if (std::shared_ptr<ARDOUR::AudioTrigger> at = std::dynamic_pointer_cast<ARDOUR::AudioTrigger> (t)) {
		if (p.tempo) { at->set_segment_tempo (*p.tempo); }
		if (p.beats) { at->set_segment_beatcnt (*p.beats); }
	}
}

static std::string
hx_cue_slot_reply (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& id, const std::string& tid, uint32_t slot, const std::string& text)
{
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, tid, slot, id, text] () -> std::string {
		std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (*sess, tid));
		if (!t || !t->triggerbox ()) {
			return jsonrpc_error (id, -32000, "The track went away");
		}
		ARDOUR::TriggerPtr tr  = t->triggerbox ()->trigger (slot);
		ARDOUR::TriggerPtr cur = t->triggerbox ()->currently_playing ();
		ARDOUR::TriggerPtr nxt = t->triggerbox ()->peek_next_trigger ();
		if (!tr) {
			return jsonrpc_error (id, -32000, "No such slot");
		}
		return hx_result (id, text, std::string ("{\"trackId\":\"") + json_escape (tid) + "\"," + hx_cue_slot_json (*sess, tr, cur && cur.get () == tr.get (), nxt && nxt.get () == tr.get ()).substr (1));
	});
}

static std::string
hx_cue_set_clip (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string                    err;
	std::shared_ptr<ARDOUR::Track> tr = hx_cue_track (session, root, err);
	if (!tr) {
		return jsonrpc_error (id, -32602, err);
	}
	uint32_t slot;
	if (!hx_cue_slot_arg (root, tr->triggerbox (), "slot", slot, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	std::optional<std::string> rid  = hx_arg_string (root, { "region_id", "regionId" });
	std::optional<std::string> file = hx_arg_string (root, { "file", "path" });
	const bool                 clear = hx_arg_bool (root, { "clear" }, false);
	if ((rid ? 1 : 0) + (file ? 1 : 0) + (clear ? 1 : 0) != 1) {
		return jsonrpc_error (id, -32602, "Give exactly one of region_id, file or clear:true");
	}
	const bool tpaudio = tr->triggerbox ()->data_type () == ARDOUR::DataType::AUDIO;
	if (rid) {
		std::shared_ptr<ARDOUR::Region> r = region_by_mcp_id (*rid);
		if (!r) {
			return jsonrpc_error (id, -32602, "Region not found");
		}
		if ((std::dynamic_pointer_cast<ARDOUR::AudioRegion> (r) != 0) != tpaudio) {
			return jsonrpc_error (id, -32602, tpaudio ? "An audio track's slots take audio regions" : "A MIDI track's slots take MIDI regions");
		}
	}
	if (file) {
		if (file->empty () || !Glib::path_is_absolute (*file)) {
			return jsonrpc_error (id, -32602, "file must be an absolute path");
		}
		if (!Glib::file_test (*file, Glib::FILE_TEST_IS_REGULAR)) {
			return jsonrpc_error (id, -32602, std::string ("File not found: ") + *file);
		}
		if (ARDOUR::SMFSource::safe_midi_file_extension (*file) == tpaudio) {
			return jsonrpc_error (id, -32602, tpaudio ? "An audio track's slots take audio files" : "A MIDI track's slots take MIDI files");
		}
		/* Hypnomix (check): a file no reader opens never arrives in the slot; refuse it now instead of holding the
		 * MCP service thread (every other request) for the 60 s wait below */
		if (tpaudio) {
			ARDOUR::SoundFileInfo info;
			std::string           emsg;
			if (!ARDOUR::AudioFileSource::get_soundfile_info (*file, info, emsg) || info.channels == 0 || info.length <= 0) {
				/* the readers' messages can be a bare NUL or other control bytes: keep only printable text */
				emsg.erase (std::remove_if (emsg.begin (), emsg.end (), [] (unsigned char ch) { return ch < 0x20 || ch == 0x7f; }), emsg.end ());
				return jsonrpc_error (id, -32602, std::string ("Not an audio file the engine can read: ") + *file + (emsg.empty () ? std::string () : " (" + emsg + ")"));
			}
		} else if (!ARDOUR::SMFSource::valid_midi_file (*file)) {
			return jsonrpc_error (id, -32602, std::string ("Not a MIDI file the engine can read: ") + *file);
		}
	}
	HxCueProps props;
	if (!hx_cue_props_parse (root, props, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	const bool        show = hx_arg_bool (root, { "show" }, true);
	const std::string tid  = tr->id ().to_s ();

	/* 1. hand the clip to the box (UI thread); remember which Trigger object is in the slot now */
	ARDOUR::Session* sess = &session;
	std::shared_ptr<const void*> old (new const void* (0));
	const std::string             r_id = rid.value_or ("");
	const std::string             path = file.value_or ("");
	std::string started = hx_run_on_ui (loop, id, 600000, [sess, tid, slot, r_id, path, clear, show, old, id] () -> std::string {
		std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (*sess, tid));
		if (!t || !t->triggerbox ()) {
			return jsonrpc_error (id, -32000, "The track went away");
		}
		std::shared_ptr<ARDOUR::TriggerBox> box = t->triggerbox ();
		ARDOUR::TriggerPtr                   cur = box->trigger (slot);
		*old                                     = cur.get ();
		if (show && !t->presentation_info ().trigger_track ()) {
			t->presentation_info ().set_trigger_track (true);
		}
		if (clear) {
			if (cur && cur->the_region ()) {
				cur->set_region (std::shared_ptr<ARDOUR::Region> ());
			}
		} else if (!r_id.empty ()) {
			std::shared_ptr<ARDOUR::Region> r = region_by_mcp_id (r_id);
			if (!r) {
				return jsonrpc_error (id, -32602, "Region not found");
			}
			/* a copy: trimming the Arrangement region later must not change the clip */
			std::shared_ptr<ARDOUR::Region> copy = ARDOUR::RegionFactory::create (std::shared_ptr<const ARDOUR::Region> (r), true);
			box->set_from_selection (slot, copy);
		} else {
			box->set_from_path (slot, path);
		}
		sess->set_dirty ();
		return "ok";
	});
	if (started != "ok") {
		return started;
	}

	/* 2. wait for the worker to load it and the process thread to swap it in */
	if (!hx_cue_wait_swap (session, loop, tid, slot, *old, clear, 60000)) {
		return jsonrpc_error (id, -32000, clear ? "The slot was not cleared within 60 s (is the engine running?)"
		                                        : "The clip did not arrive in the slot within 60 s (the file may not load, or the engine is not running)");
	}

	/* 3. settings, on the new Trigger */
	if (props.any) {
		std::string applied = hx_run_on_ui (loop, id, 10000, [sess, tid, slot, props, id] () -> std::string {
			std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (*sess, tid));
			if (!t || !t->triggerbox () || !t->triggerbox ()->trigger (slot)) {
				return jsonrpc_error (id, -32000, "The track went away");
			}
			hx_cue_props_apply (t->triggerbox ()->trigger (slot), props);
			return "ok";
		});
		if (applied != "ok") {
			return applied;
		}
	}
	return hx_cue_slot_reply (session, loop, id, tid, slot, clear ? "Slot cleared" : "Clip loaded into the slot");
}

static std::string
hx_cue_set_props (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string                    err;
	std::shared_ptr<ARDOUR::Track> tr = hx_cue_track (session, root, err);
	if (!tr) {
		return jsonrpc_error (id, -32602, err);
	}
	uint32_t slot;
	if (!hx_cue_slot_arg (root, tr->triggerbox (), "slot", slot, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	HxCueProps props;
	if (!hx_cue_props_parse (root, props, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	if (!props.any) {
		return jsonrpc_error (id, -32602, "Nothing to set: give launch_style, quantize, follow_action, follow_count, gain_db, tempo, beats, stretchable or name");
	}
	ARDOUR::Session*  sess = &session;
	const std::string tid  = tr->id ().to_s ();
	std::string       done = hx_run_on_ui (loop, id, 10000, [sess, tid, slot, props, id] () -> std::string {
		std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (*sess, tid));
		if (!t || !t->triggerbox () || !t->triggerbox ()->trigger (slot)) {
			return jsonrpc_error (id, -32000, "The track went away");
		}
		ARDOUR::TriggerPtr tg = t->triggerbox ()->trigger (slot);
		if (!tg->the_region () && (props.tempo || props.beats || props.name)) {
			return jsonrpc_error (id, -32602, "The slot is empty: tempo, beats and name need a clip");
		}
		hx_cue_props_apply (tg, props);
		return "ok";
	});
	if (done != "ok") {
		return done;
	}
	/* the process thread copies ui_state into the trigger at its next cycle */
	std::this_thread::sleep_for (std::chrono::milliseconds (60));
	return hx_cue_slot_reply (session, loop, id, tid, slot, "Slot settings changed");
}

static std::string
hx_cue_launch (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string                    err;
	std::shared_ptr<ARDOUR::Track> tr = hx_cue_track (session, root, err);
	if (!tr) {
		return jsonrpc_error (id, -32602, err);
	}
	uint32_t slot;
	if (!hx_cue_slot_arg (root, tr->triggerbox (), "slot", slot, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	std::optional<double> vel;
	if (!hx_arg_number (root, { "velocity" }, vel) || (vel && (*vel < 0 || *vel > 1))) {
		return jsonrpc_error (id, -32602, "velocity must be a number from 0 to 1");
	}
	const float       v    = vel ? (float) *vel : 1.0f;
	ARDOUR::Session*  sess = &session;
	const std::string tid  = tr->id ().to_s ();
	/* Hypnomix: a launch during a stop that is still under way (e.g. the editor's) is shut down again by the stop's
	 * butler half (TriggerBox::non_realtime_transport_stop); launch once the stop is done. */
	if (!hx_wait_pending_stop (session, 2000)) {
		return jsonrpc_error (id, -32000, "The transport is still stopping after 2 s; launch again once it has stopped");
	}
	const bool        was_rolling = session.transport_state_rolling ();
	std::string       done = hx_run_on_ui (loop, id, 10000, [sess, tid, slot, v, id] () -> std::string {
		std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (*sess, tid));
		if (!t || !t->triggerbox ()) {
			return jsonrpc_error (id, -32000, "The track went away");
		}
		ARDOUR::TriggerPtr tg = t->triggerbox ()->trigger (slot);
		if (!tg || !tg->playable ()) {
			return jsonrpc_error (id, -32602, "The slot is empty (cue_stop stops a track's clip)");
		}
		/* bang = a click on the slot; it starts on the slot's quantization and rolls the transport if stopped */
		tg->bang (v);
		return "ok";
	});
	if (done != "ok") {
		return done;
	}
	std::this_thread::sleep_for (std::chrono::milliseconds (60));
	/* Hypnomix: a stop requested just before the launch (one the guard above could not see yet: still in the
	 * session's event queue) shuts the slot down again when it lands. If the transport was rolling at the launch
	 * and has stopped since, let the stop finish; if it took the clip with it (slot stopped, transport stopped),
	 * launch once more. */
	if (was_rolling && session.transport_stopped_or_stopping ()) {
		hx_wait_pending_stop (session, 2000);
		std::string again = hx_run_on_ui (loop, id, 10000, [sess, tid, slot, v] () -> std::string {
			std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (*sess, tid));
			ARDOUR::TriggerPtr             tg = (t && t->triggerbox ()) ? t->triggerbox ()->trigger (slot) : ARDOUR::TriggerPtr ();
			if (tg && tg->playable () && tg->state () == ARDOUR::Trigger::Stopped && !sess->transport_state_rolling ()) {
				tg->bang (v);
				return "again";
			}
			return "ok";
		});
		if (again == "again") {
			std::this_thread::sleep_for (std::chrono::milliseconds (60));
		}
	}
	return hx_cue_slot_reply (session, loop, id, tid, slot, "Launched: it starts on the slot's quantization");
}

static std::string
hx_cue_stop (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string tid = hx_route_id_arg (root);
	const bool        now = hx_arg_bool (root, { "now", "immediately" }, false);
	if (!tid.empty ()) {
		std::string err;
		if (!hx_cue_track (session, root, err)) {
			return jsonrpc_error (id, -32602, err);
		}
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, tid, now, id] () -> std::string {
		if (tid.empty ()) {
			sess->trigger_stop_all (now);
			return hx_result (id, now ? "Every clip stopped" : "Every clip stops at its quantization", std::string ("{\"all\":true,\"now\":") + (now ? "true" : "false") + "}");
		}
		std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (*sess, tid));
		if (!t || !t->triggerbox ()) {
			return jsonrpc_error (id, -32000, "The track went away");
		}
		if (now) {
			t->triggerbox ()->stop_all_immediately ();
		} else {
			t->triggerbox ()->stop_all_quantized ();
		}
		return hx_result (id, now ? "The track's clip stopped" : "The track's clip stops at its quantization",
		                  std::string ("{\"trackId\":\"") + json_escape (tid) + "\",\"now\":" + (now ? "true" : "false") + "}");
	});
}

static std::string
hx_scene_launch (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::optional<double> v;
	if (!hx_arg_number (root, { "scene", "row" }, v) || !v || *v < 0 || *v != std::floor (*v) || *v >= ARDOUR::TriggerBox::default_triggers_per_box) {
		return jsonrpc_error (id, -32602, string_compose ("scene must be an integer from 0 to %1", ARDOUR::TriggerBox::default_triggers_per_box - 1));
	}
	const int32_t    scene = (int32_t) *v;
	ARDOUR::Session* sess  = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, scene, id] () -> std::string {
		/* every track's slot in this row starts on its quantization (cue-isolated slots excepted); the transport rolls */
		sess->trigger_cue_row (scene);
		return hx_result (id, string_compose ("Scene %1 launched", scene + 1), string_compose ("{\"scene\":%1}", scene));
	});
}

/* ---- ab/list, ab/use_playlist ---- */

static std::string
hx_ab_track_json (ARDOUR::Session& session, std::shared_ptr<ARDOUR::Track> const& t)
{
	std::shared_ptr<ARDOUR::Playlist> act = t->playlist ();
	std::ostringstream ss;
	ss << "{\"trackId\":\"" << json_escape (t->id ().to_s ()) << "\",\"name\":\"" << json_escape (t->name ()) << "\""
	   << ",\"activePlaylist\":" << (act ? std::string ("{\"id\":\"") + json_escape (act->id ().to_s ()) + "\",\"name\":\"" + json_escape (act->name ()) + "\"}" : std::string ("null"))
	   << ",\"playlists\":[";
	std::vector<std::shared_ptr<ARDOUR::Playlist> > pls = session.playlists ()->playlists_for_track (t);
	if (act && std::find (pls.begin (), pls.end (), act) == pls.end ()) {
		pls.insert (pls.begin (), act);
	}
	std::sort (pls.begin (), pls.end (), [&act] (std::shared_ptr<ARDOUR::Playlist> const& a, std::shared_ptr<ARDOUR::Playlist> const& b) {
		if ((a == act) != (b == act)) {
			return a == act;
		}
		if (a->name () != b->name ()) {
			return a->name () < b->name ();
		}
		return a->id () < b->id ();
	});

	for (size_t i = 0; i < pls.size (); ++i) {
		ss << (i ? "," : "") << "{\"id\":\"" << json_escape (pls[i]->id ().to_s ()) << "\",\"name\":\"" << json_escape (pls[i]->name ())
		   << "\",\"regions\":" << pls[i]->n_regions () << ",\"active\":" << (pls[i] == act ? "true" : "false") << "}";
	}


	ss << "]}";
	return ss.str ();
}

/* ------------------------------------------------------------------------
 * Hypnomix (r12-cue-capture): recording into Session cue slots, cue
 * recording to timeline markers, and capturing a cue slot's clip to the
 * Arrangement playlist.
 * (cue/record_arm, cue/record_stop, session/set_cue_record,
 *  cue/capture_to_arrangement)
 * ------------------------------------------------------------------------ */

static const char*
hx_cue_record_state_name (ARDOUR::RecordState s)
{
	switch (s) {
	case ARDOUR::Disabled:  return "disabled";
	case ARDOUR::Enabled:   return "enabled";
	case ARDOUR::Recording: return "recording";
	}
	return "disabled";
}

static std::string
hx_cue_record_arm (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string err;
	std::shared_ptr<ARDOUR::Track> tr = hx_cue_track (session, root, err);
	if (!tr) {
		return jsonrpc_error (id, -32602, err);
	}
	uint32_t slot = 0;
	if (!hx_cue_slot_arg (root, tr->triggerbox (), "slot", slot, err)) {
		return jsonrpc_error (id, -32602, err);
	}

	std::optional<double> bars_opt;
	bool has_bars = false;
	int32_t bars = 0;
	if (hx_arg_node (root, { "bars" })) {
		if (!hx_arg_number (root, { "bars" }, bars_opt) || !bars_opt || *bars_opt < 0 || *bars_opt != std::floor (*bars_opt)) {
			return jsonrpc_error (id, -32602, "bars must be a non-negative integer");
		}
		has_bars = true;
		bars = (int32_t) *bars_opt;
	}
	const bool start_transport = hx_arg_bool (root, { "start_transport" }, false);
	const std::string tid = tr->id ().to_s ();

	return hx_run_on_ui (loop, id, 10000, [&session, tid, slot, has_bars, bars, start_transport, id] () -> std::string {
		std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (session, tid));
		if (!t || !t->triggerbox ()) {
			return jsonrpc_error (id, -32000, "Track is no longer in the session");
		}
		if (t->rec_enable_control () && t->rec_enable_control ()->get_value ()) {
			return jsonrpc_error (id, -32002, "Track is record-enabled for the Arrangement; disable track record enable before arming a cue slot");
		}
		std::shared_ptr<ARDOUR::TriggerBox> box = t->triggerbox ();
		if (box->record_enabled () == ARDOUR::Recording) {
			return jsonrpc_error (id, -32002, "Track is already recording into a cue slot");
		}
		ARDOUR::TriggerPtr tg = box->trigger (slot);
		if (!tg) {
			return jsonrpc_error (id, -32602, "Slot out of range");
		}

		Temporal::BBT_Offset dur;
		if (has_bars) {
			dur = Temporal::BBT_Offset (bars, 0, 0);
			if (bars == 0) {
				tg->set_capture_duration (Temporal::BBT_Offset (0, 0, 0));
			}
		}

		box->set_record_enabled (true);
		tg->arm (dur);

		if (start_transport && !session.transport_rolling ()) {
			session.request_roll ();
		}

		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (tid) << "\""
		   << ",\"slot\":" << slot
		   << ",\"armed\":" << (tg->armed () ? "true" : "false")
		   << ",\"recordState\":\"" << hx_cue_record_state_name (box->record_enabled ()) << "\""
		   << ",\"captureDurationBars\":" << (has_bars ? bars : tg->capture_duration ().bars)
		   << ",\"transportRolling\":" << (session.transport_rolling () ? "true" : "false")
		   << "}";
		return hx_result (id, "Cue slot armed for recording", ss.str ());
	});
}

static std::string
hx_cue_record_stop (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string err;
	std::shared_ptr<ARDOUR::Track> tr = hx_cue_track (session, root, err);
	if (!tr) {
		return jsonrpc_error (id, -32602, err);
	}
	bool has_slot = false;
	uint32_t slot = 0;
	if (hx_arg_node (root, { "slot" })) {
		if (!hx_cue_slot_arg (root, tr->triggerbox (), "slot", slot, err)) {
			return jsonrpc_error (id, -32602, err);
		}
		has_slot = true;
	}
	const bool stop_transport = hx_arg_bool (root, { "stop_transport" }, false);
	const bool wait_done      = hx_arg_bool (root, { "wait" }, false);
	const std::string tid     = tr->id ().to_s ();

	/* "ok", "err:<message>", or the JSON-RPC error of a timeout */
	const std::string init_res = hx_run_on_ui (loop, id, 10000, [&session, tid, has_slot, slot, stop_transport] () -> std::string {
		std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (session, tid));
		if (!t || !t->triggerbox ()) {
			return "err:Track is no longer in the session";
		}
		std::shared_ptr<ARDOUR::TriggerBox> box = t->triggerbox ();
		if (has_slot) {
			ARDOUR::TriggerPtr tg = box->trigger (slot);
			if (!tg) {
				return "err:Slot out of range";
			}
			tg->disarm ();
		} else {
			box->disarm_all ();
		}
		if (box->record_enabled () != ARDOUR::Recording) {
			box->set_record_enabled (false);
			box->disarm ();
		}
		if (stop_transport && session.transport_rolling ()) {
			session.request_stop ();
		}
		return "ok";
	});
	if (init_res != "ok") {
		if (init_res.compare (0, 4, "err:") == 0) {
			return jsonrpc_error (id, -32000, init_res.substr (4));
		}
		return init_res;
	}

	if (wait_done) {
		const int deadline_ms = 15000;
		for (int waited = 0; waited < deadline_ms; waited += 50) {
			const std::string st = hx_run_on_ui (loop, id, 10000, [&session, tid, has_slot, slot] () -> std::string {
				std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (session, tid));
				if (!t || !t->triggerbox ()) {
					return "done";
				}
				std::shared_ptr<ARDOUR::TriggerBox> box = t->triggerbox ();
				if (box->record_enabled () == ARDOUR::Recording || box->armed ()) {
					return "wait";
				}
				if (has_slot) {
					ARDOUR::TriggerPtr tg = box->trigger (slot);
					if (tg && !tg->the_region ()) {
						return "wait";
					}
				}
				return "done";
			});
			if (st == "done") {
				break;
			}
			std::this_thread::sleep_for (std::chrono::milliseconds (50));
		}
	}

	return hx_run_on_ui (loop, id, 10000, [&session, tid, has_slot, slot, id] () -> std::string {
		std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (session, tid));
		if (!t || !t->triggerbox ()) {
			return jsonrpc_error (id, -32000, "Track is no longer in the session");
		}
		std::shared_ptr<ARDOUR::TriggerBox> box = t->triggerbox ();
		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (tid) << "\"";
		if (has_slot) {
			ARDOUR::TriggerPtr tg = box->trigger (slot);
			std::shared_ptr<ARDOUR::Region> r = tg ? tg->the_region () : std::shared_ptr<ARDOUR::Region> ();
			ss << ",\"slot\":" << slot
			   << ",\"armed\":" << (tg && tg->armed () ? "true" : "false")
			   << ",\"hasClip\":" << (r ? "true" : "false");
			if (r) {
				ss << ",\"regionId\":\"" << json_escape (r->id ().to_s ()) << "\""
				   << ",\"lengthSamples\":" << r->length_samples ();
			}
		} else {
			ss << ",\"armed\":" << (box->armed () ? "true" : "false");
		}
		ss << ",\"recordState\":\"" << hx_cue_record_state_name (box->record_enabled ()) << "\""
		   << ",\"transportRolling\":" << (session.transport_rolling () ? "true" : "false")
		   << "}";
		return hx_result (id, "Cue slot recording stopped", ss.str ());
	});
}

static std::string
hx_session_set_cue_record (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	(void) session;
	if (!hx_arg_node (root, { "enabled" })) {
		return jsonrpc_error (id, -32602, "Missing enabled (boolean)");
	}
	const bool enabled = hx_arg_bool (root, { "enabled" }, false);

	return hx_run_on_ui (loop, id, 10000, [enabled, id] () -> std::string {
		ARDOUR::TriggerBox::set_cue_recording (enabled);
		const bool cur = ARDOUR::TriggerBox::cue_recording ();
		std::ostringstream ss;
		ss << "{\"cueRecording\":" << (cur ? "true" : "false") << "}";
		return hx_result (id, cur ? "Cue recording enabled" : "Cue recording disabled", ss.str ());
	});
}

static std::string
hx_cue_capture_to_arrangement (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string err;
	std::shared_ptr<ARDOUR::Track> tr = hx_cue_track (session, root, err);
	if (!tr) {
		return jsonrpc_error (id, -32602, err);
	}
	uint32_t slot = 0;
	if (!hx_cue_slot_arg (root, tr->triggerbox (), "slot", slot, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	std::optional<double> at_sample_opt;
	if (!hx_arg_number (root, { "at_sample" }, at_sample_opt) || !at_sample_opt || *at_sample_opt < 0 || *at_sample_opt != std::floor (*at_sample_opt)) {
		return jsonrpc_error (id, -32602, "at_sample must be a non-negative integer");
	}
	const samplepos_t at_sample = (samplepos_t) *at_sample_opt;
	const std::string src_tid = tr->id ().to_s ();
	std::string dst_tid = src_tid;
	if (hx_arg_node (root, { "target_track_id" })) {
		std::optional<std::string> opt_dst = hx_arg_string (root, { "target_track_id" });
		if (!opt_dst || opt_dst->empty ()) {
			return jsonrpc_error (id, -32602, "target_track_id must be a non-empty track ID");
		}
		dst_tid = *opt_dst;
	}

	return hx_run_on_ui (loop, id, 10000, [&session, src_tid, dst_tid, slot, at_sample, id] () -> std::string {
		std::shared_ptr<ARDOUR::Track> src_tr = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (session, src_tid));
		if (!src_tr || !src_tr->triggerbox ()) {
			return jsonrpc_error (id, -32000, "Track is no longer in the session");
		}
		ARDOUR::TriggerPtr tg = src_tr->triggerbox ()->trigger (slot);
		if (!tg) {
			return jsonrpc_error (id, -32602, "Slot out of range");
		}
		std::shared_ptr<ARDOUR::Region> src_region = tg->the_region ();
		if (!src_region) {
			return jsonrpc_error (id, -32602, "The slot is empty");
		}

		std::shared_ptr<ARDOUR::Track> dst_tr = (dst_tid == src_tid)
			? src_tr
			: std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (session, dst_tid));
		if (!dst_tr) {
			return jsonrpc_error (id, -32602, "target_track_id is not a track in this session");
		}
		std::shared_ptr<ARDOUR::Playlist> pl = dst_tr->playlist ();
		if (!pl) {
			return jsonrpc_error (id, -32000, "Target track has no active playlist");
		}
		if (pl->data_type () != src_region->data_type ()) {
			return jsonrpc_error (id, -32602, "Target track data type does not match the cue slot clip");
		}

		std::shared_ptr<ARDOUR::Region> region_copy = ARDOUR::RegionFactory::create (src_region, true);
		if (!region_copy) {
			return jsonrpc_error (id, -32000, "Failed to copy clip region");
		}

		session.begin_reversible_command ("capture cue to arrangement");
		pl->clear_changes ();
		pl->clear_owned_changes ();
		pl->add_region (region_copy, Temporal::timepos_t (at_sample), 1.0, false);
		pl->rdiff_and_add_command (&session);
		session.commit_reversible_command ();

		const samplepos_t start_s = region_copy->position_sample ();
		const samplecnt_t len_s   = region_copy->length_samples ();

		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (src_tid) << "\""
		   << ",\"targetTrackId\":\"" << json_escape (dst_tid) << "\""
		   << ",\"slot\":" << slot
		   << ",\"regionId\":\"" << json_escape (region_copy->id ().to_s ()) << "\""
		   << ",\"sourceRegionId\":\"" << json_escape (src_region->id ().to_s ()) << "\""
		   << ",\"name\":\"" << json_escape (region_copy->name ()) << "\""
		   << ",\"playlistId\":\"" << json_escape (pl->id ().to_s ()) << "\""
		   << ",\"startSample\":" << start_s
		   << ",\"lengthSamples\":" << len_s
		   << ",\"endSample\":" << (start_s + len_s)
		   << ",\"undoable\":true"
		   << "}";
		return hx_result (id, "Cue clip captured to Arrangement", ss.str ());
	});
}

static bool
dispatch_hx_cue_capture_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "cue/record_arm") {
		response = hx_cue_record_arm (session, loop, root, id);
	} else if (tool_name == "cue/record_stop") {
		response = hx_cue_record_stop (session, loop, root, id);
	} else if (tool_name == "session/set_cue_record") {
		response = hx_session_set_cue_record (session, loop, root, id);
	} else if (tool_name == "cue/capture_to_arrangement") {
		response = hx_cue_capture_to_arrangement (session, loop, root, id);
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix cue recording & capture ---- */


static std::string
hx_ab_list (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string tid  = hx_route_id_arg (root);
	ARDOUR::Session*  sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, tid, id] () -> std::string {
		std::ostringstream ss;
		ss << "{\"tracks\":[";
		int n = 0;
		for (auto const& r : hx_ordered_routes (*sess)) {
			std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (r);
			if (!t || (!tid.empty () && t->id ().to_s () != tid)) {
				continue;
			}
			ss << (n++ ? "," : "") << hx_ab_track_json (*sess, t);
		}
		ss << "]}";
		if (!tid.empty () && !n) {
			return jsonrpc_error (id, -32602, "track_id is not a track in this session");
		}
		return hx_result (id, string_compose ("%1 track(s)", n), ss.str ());
	});
}

static std::string
hx_ab_use_playlist (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string                    err;
	const std::string              tid = hx_route_id_arg (root);
	std::shared_ptr<ARDOUR::Track> tr  = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (session, tid));
	if (!tr) {
		return jsonrpc_error (id, -32602, tid.empty () ? "Missing track_id" : "track_id is not a track in this session");
	}
	std::optional<std::string> pid   = hx_arg_string (root, { "playlist_id", "playlistId" });
	std::optional<std::string> pname = hx_arg_string (root, { "playlist_name", "playlistName" });
	if ((pid ? 1 : 0) + (pname ? 1 : 0) != 1) {
		return jsonrpc_error (id, -32602, "Give playlist_id or playlist_name (from ab_list)");
	}
	if (pid && !is_decimal_pbd_id_string (*pid)) {
		return jsonrpc_error (id, -32602, "playlist_id must be a decimal id string");
	}
	ARDOUR::Session* sess = &session;
	const std::string by_id = pid.value_or (""), by_name = pname.value_or ("");
	return hx_run_on_ui (loop, id, 10000, [sess, tid, by_id, by_name, id] () -> std::string {
		std::shared_ptr<ARDOUR::Track> t = std::dynamic_pointer_cast<ARDOUR::Track> (route_by_mcp_id (*sess, tid));
		if (!t) {
			return jsonrpc_error (id, -32000, "The track went away");
		}
		std::shared_ptr<ARDOUR::Playlist> pl = by_id.empty () ? sess->playlists ()->by_name (by_name) : sess->playlists ()->by_id (PBD::ID (by_id));
		if (!pl) {
			return jsonrpc_error (id, -32602, "No such playlist");
		}
		if (pl->data_type () != t->data_type ()) {
			return jsonrpc_error (id, -32602, "That playlist holds another kind of data than the track");
		}
		std::vector<std::shared_ptr<ARDOUR::Playlist> > mine = sess->playlists ()->playlists_for_track (t);
		if (pl != t->playlist () && std::find (mine.begin (), mine.end (), pl) == mine.end ()) {
			return jsonrpc_error (id, -32602, "That playlist belongs to another track");
		}
		const bool changed = pl != t->playlist ();
		if (changed && t->use_playlist (t->data_type (), pl, false)) {
			return jsonrpc_error (id, -32000, "The track could not switch to that playlist");
		}
		return hx_result (id, changed ? string_compose ("%1 now plays %2", t->name (), pl->name ()) : std::string ("Already playing that playlist"),
		                  std::string ("{\"changed\":") + (changed ? "true" : "false") + "," + hx_ab_track_json (*sess, t).substr (1));
	});
}

static bool
dispatch_hypnomix_cue_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	/* like transport_*: launching rolls the transport, which would cut a running bounce short */
	if (tool_name == "cue/launch" || tool_name == "cue/stop" || tool_name == "scene/launch") {
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		if (hx_export_active) {
			response = jsonrpc_error (id, -32003, std::string ("An export is running (") + hx_export_active->id + "): clips cannot be launched or stopped until it finishes; check export_status");
			return true;
		}
	}
	if (tool_name == "cue/list") {
		response = hx_cue_list (session, loop, root, id);
	} else if (tool_name == "cue/set_clip") {
		response = hx_cue_set_clip (session, loop, root, id);
	} else if (tool_name == "cue/set_props") {
		response = hx_cue_set_props (session, loop, root, id);
	} else if (tool_name == "cue/launch") {
		response = hx_cue_launch (session, loop, root, id);
	} else if (tool_name == "cue/stop") {
		response = hx_cue_stop (session, loop, root, id);
	} else if (tool_name == "scene/launch") {
		response = hx_scene_launch (session, loop, root, id);
	} else if (tool_name == "ab/list") {
		response = hx_ab_list (session, loop, root, id);
	} else if (tool_name == "ab/use_playlist") {
		response = hx_ab_use_playlist (session, loop, root, id);
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix cues and A/B ---- */

/* ------------------------------------------------------------------------
 * Hypnomix (mpe-input branch): MIDI input ports and the per-note monitor.
 * A separate block so it merges apart from the other Hypnomix tools.
 *
 *   midi_ports_list              read only
 *   midi_port_set_flags          changes the port's metadata (user config file port_metadata), not an undo step:
 *                                the result gives the previous flags, so a caller can put them back
 *   midi_track_connect_input     changes a track's input connections; Ardour does not keep connection
 *   midi_track_disconnect_input  changes in its undo history, so the result gives the previous connections
 *   midi_monitor_get             read only (the first call attaches a tap to the track's MIDI input: it
 *                                changes nothing in the session and nothing that is heard)
 *   midi_monitor_stop            detaches the tap (nothing in the session changes)
 * ------------------------------------------------------------------------ */

static const char*
hxm_flag_names[] = { "music", "control", "selection", "virtual", "mpe" };

static const ARDOUR::MidiPortFlags
hxm_flag_bits[] = { ARDOUR::MidiPortMusic, ARDOUR::MidiPortControl, ARDOUR::MidiPortSelection, ARDOUR::MidiPortVirtual, ARDOUR::MidiPortMPE };

static std::string
hxm_flags_json (ARDOUR::MidiPortFlags f)
{
	std::ostringstream ss;
	ss << "{";
	for (size_t i = 0; i < sizeof (hxm_flag_bits) / sizeof (hxm_flag_bits[0]); ++i) {
		ss << (i ? "," : "") << "\"" << hxm_flag_names[i] << "\":" << ((f & hxm_flag_bits[i]) ? "true" : "false");
	}
	ss << "}";
	return ss.str ();
}

static std::string
hxm_str_list (std::vector<std::string> const& v)
{
	std::ostringstream ss;
	ss << "[";
	for (size_t i = 0; i < v.size (); ++i) {
		ss << (i ? "," : "") << "\"" << json_escape (v[i]) << "\"";
	}
	ss << "]";
	return ss.str ();
}

/* MIDI ports that are not the session's own: backend IsOutput ports deliver data into the engine (direction
 * "input": controllers, virtual sources, the Dummy's midi_capture ports), IsInput ports take data out of it */
static std::vector<std::string>
hxm_external_ports (bool for_input)
{
	ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
	std::vector<std::string> ports, out;
	if (!ae || !ae->running ()) {
		return out;
	}
	ae->get_ports (std::string (), ARDOUR::DataType::MIDI, for_input ? ARDOUR::IsOutput : ARDOUR::IsInput, ports);
	for (auto const& p : ports) {
		if (ae->port_is_mine (p) && !ARDOUR::PortManager::port_is_virtual_piano (p)) {
			continue;
		}
		out.push_back (p);
	}
	return out;
}

/* the route's first MIDI input port, or null */
static std::shared_ptr<ARDOUR::MidiPort>
hxm_route_midi_in (std::shared_ptr<ARDOUR::Route> const& r)
{
	if (!r || !r->input ()) {
		return std::shared_ptr<ARDOUR::MidiPort> ();
	}
	return std::dynamic_pointer_cast<ARDOUR::MidiPort> (r->input ()->ports ()->port (ARDOUR::DataType::MIDI, 0));
}

static std::vector<std::string>
hxm_connections (std::shared_ptr<ARDOUR::Port> const& p)
{
	std::vector<std::string> c;
	if (p) {
		p->get_connections (c);
	}
	std::sort (c.begin (), c.end ());
	return c;
}

/* a port given by full name, or by its pretty or hardware name if exactly one port has it */
static std::string
hxm_resolve_port (std::string const& given, bool for_input, std::string& err)
{
	ARDOUR::AudioEngine*     ae  = ARDOUR::AudioEngine::instance ();
	std::vector<std::string> all = hxm_external_ports (for_input);
	for (auto const& p : all) {
		if (p == given) {
			return p;
		}
	}
	std::vector<std::string> hits;
	for (auto const& p : all) {
		if (ae->get_pretty_name_by_name (p) == given || ae->get_hardware_port_name_by_name (p) == given || ae->short_port_name_from_port_name (p) == given) {
			hits.push_back (p);
		}
	}
	if (hits.size () == 1) {
		return hits[0];
	}
	err = hits.empty () ? std::string ("No ") + (for_input ? "MIDI input" : "MIDI output") + " port named '" + given + "' (see midi_ports_list)"
	                    : "More than one port is called '" + given + "': give its full name from midi_ports_list";
	return std::string ();
}

static std::string
hxm_port_json (ARDOUR::Session& session, std::string const& name, bool for_input)
{
	ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
	const bool phys = ae->port_is_physical (name);
	const bool vkbd = ARDOUR::PortManager::port_is_virtual_piano (name);
	std::ostringstream ss;
	ss << "{\"name\":\"" << json_escape (name) << "\",\"prettyName\":\"" << json_escape (ae->get_pretty_name_by_name (name))
	   << "\",\"hardwareName\":\"" << json_escape (ae->get_hardware_port_name_by_name (name))
	   << "\",\"direction\":\"" << (for_input ? "input" : "output") << "\",\"physical\":" << (phys ? "true" : "false")
	   << ",\"virtualKeyboard\":" << (vkbd ? "true" : "false")
	   << ",\"controlOnly\":" << (ARDOUR::PortManager::port_is_control_only (name) ? "true" : "false")
	   << ",\"flags\":" << hxm_flags_json (ae->midi_port_metadata (name));
	/* which tracks' MIDI inputs (or outputs) it is connected to */
	ss << ",\"tracks\":[";
	int n = 0;
	for (auto const& r : hx_ordered_routes (session)) {
		std::shared_ptr<ARDOUR::IO> io = for_input ? r->input () : r->output ();
		if (!io) {
			continue;
		}
		for (uint32_t i = 0; i < io->n_ports ().n_midi (); ++i) {
			std::shared_ptr<ARDOUR::Port> p = io->ports ()->port (ARDOUR::DataType::MIDI, i);
			if (p && p->connected_to (name)) {
				ss << (n++ ? "," : "") << "{\"trackId\":\"" << json_escape (r->id ().to_s ()) << "\",\"name\":\"" << json_escape (r->name ())
				   << "\",\"port\":\"" << json_escape (p->name ()) << "\"}";
			}
		}
	}
	ss << "]}";
	return ss.str ();
}

static std::string
hxm_ports_list (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "direction" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string dir = hx_arg_string (root, { "direction" }).value_or ("input");
	if (dir != "input" && dir != "output" && dir != "all") {
		return jsonrpc_error (id, -32602, "direction must be input, output or all");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, dir, id] () -> std::string {
		ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
		if (!ae || !ae->running ()) {
			return jsonrpc_error (id, -32000, "The audio engine is not running");
		}
		std::ostringstream ss;
		ss << "{\"backend\":\"" << json_escape (ae->current_backend_name ()) << "\",\"ports\":[";
		int n = 0;
		for (int pass = 0; pass < 2; ++pass) {
			const bool for_input = pass == 0;
			if ((for_input && dir == "output") || (!for_input && dir == "input")) {
				continue;
			}
			for (auto const& p : hxm_external_ports (for_input)) {
				ss << (n++ ? "," : "") << hxm_port_json (*sess, p, for_input);
			}
		}
		ss << "]}";
		return hx_result (id, string_compose ("%1 MIDI port(s)", n), ss.str ());
	});
}

/* "true"/"false" (JSON booleans arrive as strings), absent: nullopt; anything else: error */
static bool
hxm_tristate (const pt::ptree& root, std::initializer_list<const char*> keys, std::optional<bool>& out)
{
	out = std::nullopt;
	const pt::ptree* n = hx_arg_node (root, keys);
	if (!n) {
		return true;
	}
	if (!n->empty ()) {
		return false;
	}
	if (n->data () == "true") {
		out = true;
	} else if (n->data () == "false") {
		out = false;
	} else {
		return false;
	}
	return true;
}

static std::string
hxm_port_set_flags (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "port", "music", "control", "selection", "mpe" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string given = hx_arg_string (root, { "port" }).value_or ("");
	if (given.empty ()) {
		return jsonrpc_error (id, -32602, "Missing port");
	}
	std::optional<bool> want[4];
	const char*         keys[4] = { "music", "control", "selection", "mpe" };
	const ARDOUR::MidiPortFlags bits[4] = { ARDOUR::MidiPortMusic, ARDOUR::MidiPortControl, ARDOUR::MidiPortSelection, ARDOUR::MidiPortMPE };
	int given_flags = 0;
	for (int i = 0; i < 4; ++i) {
		if (!hxm_tristate (root, { keys[i] }, want[i])) {
			return jsonrpc_error (id, -32602, std::string (keys[i]) + " must be true or false");
		}
		given_flags += want[i] ? 1 : 0;
	}
	if (!given_flags) {
		return jsonrpc_error (id, -32602, "Give at least one of music, control, selection, mpe");
	}
	if (want[0].value_or (false) && want[1].value_or (false)) {
		return jsonrpc_error (id, -32602, "A port is either music or control data, not both");
	}
	ARDOUR::Session* sess = &session;
	std::vector<std::optional<bool> > w (want, want + 4);
	return hx_run_on_ui (loop, id, 10000, [sess, given, w, bits, id] () -> std::string {
		ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
		if (!ae || !ae->running ()) {
			return jsonrpc_error (id, -32000, "The audio engine is not running");
		}
		std::string err;
		bool        for_input = true;
		std::string name      = hxm_resolve_port (given, true, err);
		if (name.empty ()) {
			std::string err2;
			name = hxm_resolve_port (given, false, err2);
			for_input = false;
			if (name.empty ()) {
				return jsonrpc_error (id, -32602, err);
			}
		}
		if (ARDOUR::PortManager::port_is_virtual_piano (name)) {
			return jsonrpc_error (id, -32602, "The virtual keyboard's flags are fixed");
		}
		const ARDOUR::MidiPortFlags before = ae->midi_port_metadata (name);
		std::vector<std::optional<bool> > ww = w;
		/* music and control exclude each other: setting one clears the other */
		if (ww[0].value_or (false) && !ww[1]) {
			ww[1] = false;
		}
		if (ww[1].value_or (false) && !ww[0]) {
			ww[0] = false;
		}
		int add = 0, rem = 0;
		for (int i = 0; i < 4; ++i) {
			if (!ww[i]) {
				continue;
			}
			if (*ww[i]) {
				add |= bits[i];
			} else {
				rem |= bits[i];
			}
		}
		if (rem) {
			ae->remove_midi_port_flags (name, ARDOUR::MidiPortFlags (rem));
		}
		if (add) {
			ae->add_midi_port_flags (name, ARDOUR::MidiPortFlags (add));
		}
		const ARDOUR::MidiPortFlags after = ae->midi_port_metadata (name);
		std::ostringstream ss;
		ss << "{\"changed\":" << (before != after ? "true" : "false") << ",\"previous\":" << hxm_flags_json (before)
		   << ",\"port\":" << hxm_port_json (*sess, name, for_input) << "}";
		return hx_result (id, before != after ? std::string ("Flags of ") + name + " changed" : std::string ("Flags unchanged"), ss.str ());
	});
}

static std::string
hxm_track_input (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id, bool connect)
{
	std::string bad;
	if (connect ? hx2_unknown_args (root, { "track_id", "trackId", "port", "exclusive" }, bad)
	            : hx2_unknown_args (root, { "track_id", "trackId", "port" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string tid = hx_arg_string (root, { "track_id", "trackId" }).value_or ("");
	if (tid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	if (!is_decimal_pbd_id_string (tid)) {
		return jsonrpc_error (id, -32602, "track_id must be a decimal id string (from tracks_list)");
	}
	const std::optional<std::string> given = hx_arg_string (root, { "port" });
	if (connect && (!given || given->empty ())) {
		return jsonrpc_error (id, -32602, "Missing port");
	}
	std::optional<bool> excl;
	if (!hxm_tristate (root, { "exclusive" }, excl)) {
		return jsonrpc_error (id, -32602, "exclusive must be true or false");
	}
	const bool       exclusive = excl.value_or (false);
	ARDOUR::Session* sess      = &session;
	const std::string want     = given.value_or ("");
	return hx_run_on_ui (loop, id, 10000, [sess, tid, want, exclusive, connect, id] () -> std::string {
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, tid);
		if (!r) {
			return jsonrpc_error (id, -32602, "track_id is not a track or bus in this session");
		}
		std::shared_ptr<ARDOUR::MidiPort> mp = hxm_route_midi_in (r);
		if (!mp) {
			return jsonrpc_error (id, -32602, "That track has no MIDI input");
		}
		std::string name;
		if (!want.empty ()) {
			std::string err;
			name = hxm_resolve_port (want, true, err);
			if (name.empty ()) {
				/* a connected port that has since gone away can still be disconnected by its name */
				if (!connect && mp->connected_to (want)) {
					name = want;
				} else {
					return jsonrpc_error (id, -32602, err);
				}
			}
		}
		const std::vector<std::string> before = hxm_connections (mp);
		int rv = 0;
		if (connect) {
			if (exclusive) {
				for (auto const& c : before) {
					if (c != name) {
						rv |= r->input ()->disconnect (mp, c);
					}
				}
			}
			if (!mp->connected_to (name)) {
				rv |= r->input ()->connect (mp, name);
			}
		} else if (!name.empty ()) {
			if (mp->connected_to (name)) {
				rv |= r->input ()->disconnect (mp, name);
			}
		} else {
			for (auto const& c : before) {
				rv |= r->input ()->disconnect (mp, c);
			}
		}
		const std::vector<std::string> after = hxm_connections (mp);
		if (rv) {
			return jsonrpc_error (id, -32000, "The engine refused the connection change (now connected to: " + (after.empty () ? std::string ("nothing") : after[0]) + ")");
		}
		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (r->id ().to_s ()) << "\",\"name\":\"" << json_escape (r->name ()) << "\",\"inputPort\":\"" << json_escape (mp->name ())
		   << "\",\"changed\":" << (before != after ? "true" : "false") << ",\"previous\":" << hxm_str_list (before) << ",\"connections\":" << hxm_str_list (after) << "}";
		return hx_result (id, after.empty () ? r->name () + "'s MIDI input is connected to nothing" : r->name () + "'s MIDI input: " + after[0] + (after.size () > 1 ? string_compose (" and %1 more", after.size () - 1) : std::string ()), ss.str ());
	});
}

/* ---- the per-note monitor ---- */

struct HxmTap {
	std::weak_ptr<ARDOUR::MidiPort>      port;
	std::unique_ptr<ARDOUR::MidiInputTap> tap;
	std::string                          port_name;
};

static std::mutex                   hxm_taps_mutex; /* service and UI threads only, never the process thread */
static std::map<std::string, HxmTap> hxm_taps;      /* by route id */

/* take the tap off its port; once the process lock was held no cycle can still be writing to it */
static void
hxm_detach (HxmTap& t)
{
	std::shared_ptr<ARDOUR::MidiPort> p = t.port.lock ();
	ARDOUR::AudioEngine*              ae = ARDOUR::AudioEngine::instance ();
	if (p && p->input_tap () == t.tap.get ()) {
		p->set_input_tap (nullptr);
	}
	if (ae) {
		PBD::Mutex::Lock lm (ae->process_lock ());
	}
	t.tap.reset ();
}

static void
hxm_detach_all ()
{
	std::lock_guard<std::mutex> lk (hxm_taps_mutex);
	for (auto& kv : hxm_taps) {
		hxm_detach (kv.second);
	}
	hxm_taps.clear ();
}

static const char*
hxm_rpn_name (uint16_t p)
{
	switch (p) {
		case 0: return "pitch_bend_range";
		case 1: return "fine_tuning";
		case 2: return "coarse_tuning";
		case 5: return "modulation_depth_range";
		case 6: return "mpe_configuration";
		case 0x3fff: return "null";
		default: return "other";
	}
}

/* 0-based channel: true if it is the zone's global channel under what the tap saw (lower zone by default) */
static bool
hxm_is_global (ARDOUR::MidiInputTap::State const& s, int c)
{
	if (s.upper_members >= 0) {
		if (c == 15) {
			return true;
		}
		if (s.upper_members > 0 && c >= 15 - s.upper_members) {
			return false; /* a member of the upper zone (15 members reach channel 1) */
		}
	}
	return c == 0;
}

static const char*
hxm_role (ARDOUR::MidiInputTap::State const& s, int c)
{
	if (s.upper_members > 0 && c >= 15 - s.upper_members && c < 15) {
		return "member (upper zone)";
	}
	if (c == 15 && s.upper_members >= 0) {
		return "global (upper zone)";
	}
	if (c == 0) {
		return s.lower_members >= 0 ? "global (lower zone)" : "global (lower zone, assumed)";
	}
	if (s.lower_members >= 0) {
		return c <= s.lower_members ? "member (lower zone)" : "outside the zone";
	}
	return "member (lower zone, assumed)";
}

static double
hxm_range (ARDOUR::MidiInputTap::State const& s, int c, const char*& source)
{
	ARDOUR::MidiInputTap::Channel const& ch = s.ch[c];
	/* MPE: RPN 0 on any member channel sets the range of every member of its zone, so a member uses the
	 * newer of its own RPN 0 and the last one seen on another member channel */
	const auto upper = [&s] (int k) { return s.upper_members > 0 && k < 15 && k >= 15 - s.upper_members; };
	if (!hxm_is_global (s, c) && s.member_range_seen && upper (c) == upper (s.member_range_ch)
	    && (!ch.range_seen || s.member_range_time > ch.range_time)) {
		source = s.member_range_ch == c ? "rpn0" : "rpn0 (zone)";
		return s.member_range_semis + s.member_range_cents / 100.0;
	}
	if (ch.range_seen) {
		source = "rpn0";
		return ch.range_semis + ch.range_cents / 100.0;
	}
	/* no track MPE setting yet (plan step B3): the specification's defaults after a configuration message */
	source = "default";
	return hxm_is_global (s, c) ? 2.0 : 48.0;
}

static std::string
hxm_num (double v, int prec = 4)
{
	char b[48];
	snprintf (b, sizeof (b), "%.*f", prec, v);
	return b;
}

static std::string
hxm_event_json (ARDOUR::MidiInputTap::State const& s, ARDOUR::MidiInputTap::Event const& e, uint64_t index, int64_t t0, uint32_t rate)
{
	std::ostringstream ss;
	const uint8_t st = e.data[0];
	ss << "{\"index\":" << index << ",\"time\":" << e.time << ",\"ms\":" << hxm_num (t0 >= 0 ? (e.time - t0) * 1000.0 / rate : 0.0, 3);
	char hex[16];
	std::string bytes;
	for (int i = 0; i < std::min<int> (e.size, 3); ++i) {
		snprintf (hex, sizeof (hex), "%s%02X", i ? " " : "", e.data[i]);
		bytes += hex;
	}
	if (e.size > 3) {
		bytes += " ...";
	}
	ss << ",\"bytes\":\"" << bytes << "\",\"size\":" << (int)e.size;
	if (st >= 0xf0) {
		ss << ",\"type\":\"" << (st == 0xf0 ? "sysex" : st >= 0xf8 ? "realtime" : "system") << "\"}";
		return ss.str ();
	}
	const int c = st & 0x0f;
	ss << ",\"ch\":" << (c + 1);
	switch (st & 0xf0) {
		case 0x90:
			if (e.data[2]) {
				ss << ",\"type\":\"note_on\",\"key\":" << (int)e.data[1] << ",\"vel\":" << (int)e.data[2];
				break;
			}
			/* fall through */
		case 0x80:
			ss << ",\"type\":\"note_off\",\"key\":" << (int)e.data[1] << ",\"vel\":" << (int)e.data[2];
			break;
		case 0xe0: {
			const int   raw = (e.data[1] & 0x7f) | ((e.data[2] & 0x7f) << 7);
			const char* src = "";
			const double rng = hxm_range (s, c, src);
			ss << ",\"type\":\"bend\",\"value\":" << raw << ",\"semitones\":" << hxm_num ((raw - 8192) / 8192.0 * rng);
			break;
		}
		case 0xd0:
			ss << ",\"type\":\"pressure\",\"value\":" << (int)e.data[1];
			break;
		case 0xa0:
			ss << ",\"type\":\"poly_pressure\",\"key\":" << (int)e.data[1] << ",\"value\":" << (int)e.data[2];
			break;
		case 0xc0:
			ss << ",\"type\":\"program\",\"value\":" << (int)e.data[1];
			break;
		case 0xb0:
			ss << ",\"type\":\"cc\",\"cc\":" << (int)e.data[1] << ",\"value\":" << (int)e.data[2];
			break;
		default:
			ss << ",\"type\":\"other\"";
	}
	if (e.after_on) {
		ss << ",\"afterNoteOn\":true";
	}
	ss << "}";
	return ss.str ();
}

static std::string
hxm_channel_json (ARDOUR::MidiInputTap::State const& s, int c)
{
	ARDOUR::MidiInputTap::Channel const& ch = s.ch[c];
	const char*  src = "";
	const double rng = hxm_range (s, c, src);
	std::ostringstream ss;
	ss << "{\"ch\":" << (c + 1) << ",\"role\":\"" << hxm_role (s, c) << "\",\"activeNotes\":[";
	for (int i = 0; i < ch.n_notes; ++i) {
		ss << (i ? "," : "") << "{\"key\":" << (int)ch.notes[i].key << ",\"vel\":" << (int)ch.notes[i].vel << ",\"onTime\":" << ch.notes[i].on_time << "}";
	}
	ss << "],\"bend\":{\"raw\":" << ch.bend << ",\"semitones\":" << hxm_num ((ch.bend - 8192) / 8192.0 * rng) << ",\"range\":" << hxm_num (rng, 2)
	   << ",\"rangeSource\":\"" << src << "\",\"seen\":" << (ch.bend_seen ? "true" : "false") << "}"
	   << ",\"pressure\":" << (ch.pressure_seen ? std::to_string (ch.pressure) : std::string ("null"))
	   << ",\"slide\":" << (ch.cc74_seen ? std::to_string (ch.cc74) : std::string ("null"));
	if (ch.last_rpn.valid) {
		ss << ",\"lastRpn\":{\"param\":" << ch.last_rpn.param << ",\"name\":\"" << hxm_rpn_name (ch.last_rpn.param) << "\",\"msb\":" << (int)ch.last_rpn.msb
		   << ",\"lsb\":" << (int)ch.last_rpn.lsb << ",\"time\":" << ch.last_rpn.time << "}";
	} else {
		ss << ",\"lastRpn\":null";
	}
	ss << ",\"counts\":{\"events\":" << ch.events << ",\"noteOn\":" << ch.note_ons << ",\"noteOff\":" << ch.note_offs << ",\"bend\":" << ch.bends
	   << ",\"pressure\":" << ch.pressures << ",\"slide\":" << ch.cc74s << ",\"otherCc\":" << ch.other_ccs << ",\"polyPressure\":" << ch.poly_pressures
	   << ",\"program\":" << ch.programs << "}"
	   << ",\"eventsPerSecond\":" << ch.last_window_events
	   << ",\"flags\":{\"expressionAfterNoteOn\":" << ch.expr_after_on << ",\"noteOnsWithInitialValues\":" << ch.expr_before_on
	   << ",\"bendOffCentreAtNoteOff\":" << ch.off_centre_at_off << ",\"staleBendAtNoteOn\":" << ch.stale_bend_at_on
	   << ",\"channelReuse\":" << ch.reuse << ",\"notesNotTracked\":" << ch.lost_notes << "}}";
	return ss.str ();
}

static std::string
hxm_monitor_get (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId", "since", "max_events", "maxEvents", "all_channels", "allChannels", "reset" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string tid = hx_arg_string (root, { "track_id", "trackId" }).value_or ("");
	if (tid.empty () || !is_decimal_pbd_id_string (tid)) {
		return jsonrpc_error (id, -32602, tid.empty () ? "Missing track_id" : "track_id must be a decimal id string (from tracks_list)");
	}
	std::optional<double> since_d, max_d;
	if (!hx_arg_number (root, { "since" }, since_d) || !hx_arg_number (root, { "max_events", "maxEvents" }, max_d)) {
		return jsonrpc_error (id, -32602, "since and max_events must be numbers");
	}
	/* since above 2^53 is refused: a double that large is not a whole count, and casting it to uint64_t is undefined */
	if ((since_d && (*since_d < 0 || *since_d > 9007199254740992.0 || *since_d != std::floor (*since_d))) || (max_d && (*max_d < 0 || *max_d > ARDOUR::MidiInputTap::RingSize || *max_d != std::floor (*max_d)))) {
		return jsonrpc_error (id, -32602, string_compose ("since must be a whole number >= 0; max_events 0..%1", (int)ARDOUR::MidiInputTap::RingSize));
	}
	std::optional<bool> all_ch, reset;
	if (!hxm_tristate (root, { "all_channels", "allChannels" }, all_ch) || !hxm_tristate (root, { "reset" }, reset)) {
		return jsonrpc_error (id, -32602, "all_channels and reset must be true or false");
	}
	const uint64_t since = since_d ? (uint64_t)*since_d : 0;
	const size_t   maxev = max_d ? (size_t)*max_d : 64;

	ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
	if (!ae || !ae->running ()) {
		return jsonrpc_error (id, -32000, "The audio engine is not running");
	}
	std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (session, tid);
	if (!r) {
		return jsonrpc_error (id, -32602, "track_id is not a track or bus in this session");
	}
	std::shared_ptr<ARDOUR::MidiPort> mp = hxm_route_midi_in (r);
	if (!mp) {
		return jsonrpc_error (id, -32602, "That track has no MIDI input");
	}

	std::lock_guard<std::mutex> lk (hxm_taps_mutex);
	HxmTap& t        = hxm_taps[tid];
	bool    attached = false;
	if (!t.tap || t.port.lock () != mp || mp->input_tap () != t.tap.get ()) {
		if (t.tap) {
			hxm_detach (t);
		}
		t.tap.reset (new ARDOUR::MidiInputTap (ae->sample_rate ()));
		t.port      = mp;
		t.port_name = mp->name ();
		{
			PBD::Mutex::Lock lm (ae->process_lock ());
			mp->set_input_tap (t.tap.get ());
		}
		attached = true;
	}
	if (reset.value_or (false) && !attached) {
		t.tap->request_reset ();
		/* the writer clears before its next event; until then the reader shows the old state */
	}

	ARDOUR::MidiInputTap::State st;
	if (!t.tap->read_state (st)) {
		return jsonrpc_error (id, -32000, "The monitor was busy: try again");
	}
	std::vector<ARDOUR::MidiInputTap::Event> evs (std::max<size_t> (maxev, 1));
	uint64_t first = 0, total = 0;
	const size_t n = maxev ? t.tap->read_events (since, evs.data (), maxev, first, total) : 0;
	if (!maxev) {
		total = st.events;
		first = total;
	}
	const uint32_t rate = t.tap->sample_rate ();
	const bool     all  = all_ch.value_or (false);

	std::ostringstream ss;
	ss << "{\"trackId\":\"" << json_escape (r->id ().to_s ()) << "\",\"name\":\"" << json_escape (r->name ()) << "\",\"inputPort\":\"" << json_escape (mp->name ())
	   << "\",\"connections\":" << hxm_str_list (hxm_connections (mp)) << ",\"attachedNow\":" << (attached ? "true" : "false")
	   << ",\"sampleRate\":" << rate << ",\"engineTime\":" << ae->sample_time () << ",\"firstTime\":" << st.first_time << ",\"lastTime\":" << st.last_time
	   << ",\"events\":" << total << ",\"eventsPerSecond\":" << st.last_window_events << ",\"sysex\":" << st.sysex << ",\"realtime\":" << st.realtime
	   << ",\"zone\":{\"lower\":" << (st.lower_members >= 0 ? string_compose ("{\"members\":%1,\"time\":%2}", (int)st.lower_members, st.lower_cfg_time) : std::string ("null"))
	   << ",\"upper\":" << (st.upper_members >= 0 ? string_compose ("{\"members\":%1,\"time\":%2}", (int)st.upper_members, st.upper_cfg_time) : std::string ("null"))
	   << ",\"source\":\"" << (st.lower_members >= 0 || st.upper_members >= 0 ? "configuration message" : "none seen: lower zone assumed, bend ranges 2 (global) and 48 (members)") << "\"}";
	uint64_t f_after = 0, f_init = 0, f_offc = 0, f_stale = 0, f_reuse = 0;
	for (int c = 0; c < 16; ++c) {
		f_after += st.ch[c].expr_after_on;
		f_init += st.ch[c].expr_before_on;
		f_offc += st.ch[c].off_centre_at_off;
		f_stale += st.ch[c].stale_bend_at_on;
		f_reuse += st.ch[c].reuse;
	}
	ss << ",\"flags\":{\"expressionAfterNoteOn\":" << f_after << ",\"noteOnsWithInitialValues\":" << f_init << ",\"bendOffCentreAtNoteOff\":" << f_offc
	   << ",\"staleBendAtNoteOn\":" << f_stale << ",\"channelReuse\":" << f_reuse << "}";
	ss << ",\"channels\":[";
	int nc = 0;
	for (int c = 0; c < 16; ++c) {
		if (!all && st.ch[c].events == 0) {
			continue;
		}
		ss << (nc++ ? "," : "") << hxm_channel_json (st, c);
	}
	ss << "],\"recent\":[";
	for (size_t i = 0; i < n; ++i) {
		ss << (i ? "," : "") << hxm_event_json (st, evs[i], first + i, st.first_time, rate);
	}
	ss << "],\"firstIndex\":" << first << ",\"nextSince\":" << total << ",\"missed\":" << (first > since ? first - since : 0) << "}";
	return hx_result (id, attached ? std::string ("Monitor attached to ") + mp->name () + ": call again to see what arrives" : string_compose ("%1 event(s), %2 shown", total, n), ss.str ());
}

static std::string
hxm_monitor_stop (const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::optional<std::string> tid = hx_arg_string (root, { "track_id", "trackId" });
	if (tid && !is_decimal_pbd_id_string (*tid)) {
		return jsonrpc_error (id, -32602, "track_id must be a decimal id string (from tracks_list)");
	}
	int n = 0;
	{
		std::lock_guard<std::mutex> lk (hxm_taps_mutex);
		for (auto it = hxm_taps.begin (); it != hxm_taps.end ();) {
			if (tid && it->first != *tid) {
				++it;
				continue;
			}
			if (it->second.tap) {
				++n;
			}
			hxm_detach (it->second);
			it = hxm_taps.erase (it);
		}
	}
	return hx_result (id, string_compose ("%1 monitor(s) stopped", n), string_compose ("{\"stopped\":%1}", n));
}

struct HxLinkSessionGuard {
	std::mutex            mutex;
	ARDOUR::Session*      session                  = nullptr;
	PBD::EventLoop*       loop                     = nullptr;
	bool                  alive                    = false;
	bool                  last_rolling             = false;
	std::atomic<bool>     applying_tempo_from_link { false };
	PBD::ScopedConnection drop_conn;
	PBD::ScopedConnection transport_conn;
	PBD::ScopedConnection tempo_conn;

	void invalidate ()
	{
		std::lock_guard<std::mutex> lk (mutex);
		alive   = false;
		session = nullptr;
		loop    = nullptr;
		drop_conn.disconnect ();
		transport_conn.disconnect ();
		tempo_conn.disconnect ();
	}
};

static std::mutex                            hx_link_mutex;
static std::unique_ptr<Hypnomix::LinkBridge> hx_link_instance;
static std::shared_ptr<HxLinkSessionGuard>   hx_link_guard;

static void
hx_apply_link_tempo (ARDOUR::Session& session, double bpm, HxLinkSessionGuard* guard = nullptr)
{
	const double clamped = std::clamp (bpm, 20.0, 999.0);
	bool         writing = false; /* a throw after write_copy must still release the map's write lock */
	if (guard) {
		guard->applying_tempo_from_link.store (true);
	}
	try {
		Temporal::TempoMap::WritableSharedPtr map (Temporal::TempoMap::write_copy ());
		writing = true;
		if (map->tempos ().size () > 1) {
			/* Refuse to overwrite a multi-tempo map; Link only follows single-tempo sessions. */
			writing = false;
			Temporal::TempoMap::abort_update ();
			Temporal::TempoMap::fetch ();
			if (guard) {
				guard->applying_tempo_from_link.store (false);
			}
			return;
		}
		const double cur = map->metric_at (Temporal::timepos_t (session.transport_sample ())).tempo ().quarter_notes_per_minute ();
		if (std::abs (cur - clamped) < 0.01) {
			writing = false;
			Temporal::TempoMap::abort_update ();
			Temporal::TempoMap::fetch ();
			if (guard) {
				guard->applying_tempo_from_link.store (false);
			}
			return;
		}
		map->set_tempo (Temporal::Tempo (clamped, clamped, 4), Temporal::timepos_t (Temporal::AudioTime));
		writing = false;
		Temporal::TempoMap::update (map);
		Temporal::TempoMap::fetch ();
	} catch (...) {
		if (writing) {
			Temporal::TempoMap::abort_update ();
			Temporal::TempoMap::fetch ();
		}
	}
	if (guard) {
		guard->applying_tempo_from_link.store (false);
	}
}

static bool
hx_link_snapshot_if_enabled (double quantum, Hypnomix::LinkSnapshot& out)
{
	std::lock_guard<std::mutex> lk (hx_link_mutex);
	if (!hx_link_instance || !hx_link_instance->is_enabled ()) {
		return false;
	}
	out = hx_link_instance->snapshot (quantum);
	return true;
}

static void
hx_link_notify_transport (bool playing)
{
	std::lock_guard<std::mutex> lk (hx_link_mutex);
	if (hx_link_instance && hx_link_instance->is_enabled () && hx_link_instance->is_start_stop_sync_enabled ()) {
		if (hx_link_instance->snapshot (4.0).is_playing != playing) {
			hx_link_instance->set_is_playing (playing);
		}
	}
}

static void
hx_link_notify_tempo (double bpm)
{
	std::lock_guard<std::mutex> lk (hx_link_mutex);
	if (hx_link_instance && hx_link_instance->is_enabled ()) {
		const double clamped = std::clamp (bpm, 20.0, 999.0);
		if (std::abs (hx_link_instance->snapshot (4.0).tempo - clamped) >= 0.01) {
			hx_link_instance->set_tempo (clamped);
		}
	}
}

static void
hx_link_disable_if_active ()
{
	std::lock_guard<std::mutex> lk (hx_link_mutex);
	if (hx_link_instance && hx_link_instance->is_enabled ()) {
		hx_link_instance->set_enabled (false);
	}
}

static Hypnomix::LinkBridge&
hx_link_for_session (ARDOUR::Session& session, PBD::EventLoop* loop = nullptr)
{
	std::lock_guard<std::mutex> lk (hx_link_mutex);
	if (!hx_link_instance) {
		double init_bpm = 120.0;
		try {
			Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::fetch ());
			init_bpm = tmap->metric_at (Temporal::timepos_t (session.transport_sample ())).tempo ().quarter_notes_per_minute ();
		} catch (...) {
		}
		hx_link_instance = std::make_unique<Hypnomix::LinkBridge> (init_bpm);
	}
	const bool need_rebind = !hx_link_guard || hx_link_guard->session != &session || (loop != nullptr && hx_link_guard->loop == nullptr);
	if (need_rebind && loop != nullptr) {
		if (hx_link_guard) {
			hx_link_guard->invalidate ();
		}
		auto guard = std::make_shared<HxLinkSessionGuard> ();
		guard->session      = &session;
		guard->loop         = loop;
		guard->alive        = true;
		guard->last_rolling = session.transport_rolling ();
		std::weak_ptr<HxLinkSessionGuard> wguard = guard;
		session.DropReferences.connect_same_thread (guard->drop_conn, [wguard] () {
			if (auto g = wguard.lock ()) {
				g->invalidate ();
			}
		});
		/* TransportStateChange is emitted from the process thread on start; queue the
		 * Link commit (mutexes, allocation) onto the surface's event loop, not the RT thread. */
		session.TransportStateChange.connect (guard->transport_conn, MISSING_INVALIDATOR, [wguard] () {
			auto g = wguard.lock ();
			if (!g) {
				return;
			}
			bool rolling = false;
			bool changed = false;
			{
				std::lock_guard<std::mutex> glk (g->mutex);
				if (!g->alive || !g->session) {
					return;
				}
				rolling = g->session->transport_rolling ();
				if (rolling != g->last_rolling) {
					g->last_rolling = rolling;
					changed         = true;
				}
			}
			if (changed) {
				hx_link_notify_transport (rolling);
			}
		}, loop);
		Temporal::TempoMap::MapChanged.connect_same_thread (guard->tempo_conn, [wguard] () {
			auto g = wguard.lock ();
			if (!g || g->applying_tempo_from_link.load ()) {
				return;
			}
			double bpm = 0.0;
			{
				std::lock_guard<std::mutex> glk (g->mutex);
				if (!g->alive || !g->session) {
					return;
				}
				try {
					Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::fetch ());
					bpm = tmap->metric_at (Temporal::timepos_t (g->session->transport_sample ())).tempo ().quarter_notes_per_minute ();
				} catch (...) {
					return;
				}
			}
			if (bpm >= 20.0 && bpm <= 999.0) {
				hx_link_notify_tempo (bpm);
			}
		});
		hx_link_guard = guard;

		hx_link_instance->set_start_stop_callback ([guard] (bool is_playing) {
			PBD::EventLoop* lp = nullptr;
			{
				std::lock_guard<std::mutex> glk (guard->mutex);
				if (!guard->alive || !guard->session || !guard->loop) {
					return;
				}
				lp = guard->loop;
			}
			lp->call_slot (MISSING_INVALIDATOR, [guard, is_playing] () {
				ARDOUR::Session* s = nullptr;
				{
					std::lock_guard<std::mutex> glk (guard->mutex);
					if (!guard->alive || !guard->session) {
						return;
					}
					s = guard->session;
				}
				if (is_playing) {
					s->request_roll ();
				} else {
					s->request_stop ();
				}
			});
		});

		hx_link_instance->set_tempo_callback ([guard] (double bpm) {
			PBD::EventLoop* lp = nullptr;
			{
				std::lock_guard<std::mutex> glk (guard->mutex);
				if (!guard->alive || !guard->session || !guard->loop) {
					return;
				}
				lp = guard->loop;
			}
			lp->call_slot (MISSING_INVALIDATOR, [guard, bpm] () {
				ARDOUR::Session* s = nullptr;
				{
					std::lock_guard<std::mutex> glk (guard->mutex);
					if (!guard->alive || !guard->session) {
						return;
					}
					s = guard->session;
				}
				hx_apply_link_tempo (*s, bpm, guard.get ());
			});
		});
	}
	return *hx_link_instance;
}

static double
hx_session_quantum (ARDOUR::Session& session)
{
	try {
		Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::fetch ());
		const double q = tmap->metric_at (Temporal::timepos_t (session.transport_sample ())).meter ().divisions_per_bar ();
		if (q > 0.0) {
			return q;
		}
	} catch (...) {
	}
	return 4.0;
}

static std::string
hx_link_state_json (ARDOUR::Session& session, PBD::EventLoop* loop = nullptr)
{
	auto& bridge = hx_link_for_session (session, loop);
	const auto snap = bridge.snapshot (hx_session_quantum (session));
	std::ostringstream ss;
	ss << "{\"enabled\":" << (snap.enabled ? "true" : "false")
	   << ",\"startStopSync\":" << (snap.start_stop_sync ? "true" : "false")
	   << ",\"numPeers\":" << snap.num_peers
	   << ",\"tempo\":" << snap.tempo
	   << ",\"beat\":" << snap.beat
	   << ",\"phase\":" << snap.phase
	   << ",\"quantum\":" << snap.quantum
	   << ",\"isPlaying\":" << (snap.is_playing ? "true" : "false")
	   << "}";
	return ss.str ();
}

static std::string
hx_midi_clock_send (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	(void)loop;
	auto en_node = root.get_child_optional ("params.arguments.enabled");
	if (!en_node) {
		return jsonrpc_error (id, -32602, "Missing required boolean argument 'enabled'.");
	}
	const std::string en_raw = en_node->data ();
	if (en_raw != "true" && en_raw != "false") {
		return jsonrpc_error (id, -32602, "Argument 'enabled' must be a boolean (true or false).");
	}
	const bool enabled = (en_raw == "true");

	std::string resolved_port;
	if (auto p_opt = get_optional_std<std::string> (root, "params.arguments.port")) {
		if (!p_opt->empty ()) {
			std::string err;
			resolved_port = hxm_resolve_port (*p_opt, /*for_input=*/false, err);
			if (resolved_port.empty ()) {
				return jsonrpc_error (id, -32602, err);
			}
		}
	}

	auto out_port = session.midi_clock_output_port ();
	if (!resolved_port.empty ()) {
		if (!out_port) {
			return jsonrpc_error (id, -32001, "MIDI Clock output port is not available.");
		}
		out_port->disconnect_all ();
		if (out_port->connect (resolved_port) != 0) {
			return jsonrpc_error (id, -32001, std::string ("Could not connect MIDI Clock out to '") + resolved_port + "'.");
		}
	}

	ARDOUR::Config->set_send_midi_clock (enabled);

	std::vector<std::string> conns = hxm_connections (out_port);
	std::ostringstream ss;
	ss << "{\"enabled\":" << (ARDOUR::Config->get_send_midi_clock () ? "true" : "false")
	   << ",\"midiClockOutPort\":\"" << json_escape (out_port ? out_port->name () : std::string ()) << "\""
	   << ",\"connections\":" << hxm_str_list (conns)
	   << ",\"undoable\":false}";
	return hx_result (id, enabled ? "MIDI clock send enabled" : "MIDI clock send disabled", ss.str ());
}

static bool
dispatch_hxm_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "midi_ports_list") {
		response = hx_guarded (id, [&] () { return hxm_ports_list (session, loop, root, id); });
	} else if (tool_name == "midi_port_set_flags") {
		response = hx_guarded (id, [&] () { return hxm_port_set_flags (session, loop, root, id); });
	} else if (tool_name == "midi_track_connect_input") {
		response = hx_guarded (id, [&] () { return hxm_track_input (session, loop, root, id, true); });
	} else if (tool_name == "midi_track_disconnect_input") {
		response = hx_guarded (id, [&] () { return hxm_track_input (session, loop, root, id, false); });
	} else if (tool_name == "midi_monitor_get") {
		response = hx_guarded (id, [&] () { return hxm_monitor_get (session, loop, root, id); });
	} else if (tool_name == "midi_monitor_stop") {
		response = hx_guarded (id, [&] () { return hxm_monitor_stop (root, id); });
	} else if (tool_name == "midi_clock_send") {
		response = hx_guarded (id, [&] () { return hx_midi_clock_send (session, loop, root, id); });
	} else if (tool_name == "link_get_state") {
		response = hx_guarded (id, [&] () {
			return hx_result (id, "Ableton Link state", hx_link_state_json (session, loop));
		});
	} else if (tool_name == "link_set_enabled") {
		response = hx_guarded (id, [&] () -> std::string {
			auto en_node = root.get_child_optional ("params.arguments.enabled");
			if (!en_node || (en_node->data () != "true" && en_node->data () != "false")) {
				return jsonrpc_error (id, -32602, "Argument 'enabled' must be a boolean (true or false).");
			}
			const bool en = (en_node->data () == "true");
			auto& bridge = hx_link_for_session (session, loop);
			bridge.set_enabled (en);
			return hx_result (id, en ? "Ableton Link enabled" : "Ableton Link disabled", hx_link_state_json (session, loop));
		});
	} else if (tool_name == "link_set_tempo") {
		response = hx_guarded (id, [&] () -> std::string {
			auto bpm_opt = get_optional_std<double> (root, "params.arguments.bpm");
			if (!bpm_opt || !std::isfinite (*bpm_opt) || *bpm_opt < 20.0 || *bpm_opt > 999.0) {
				return jsonrpc_error (id, -32602, "Argument 'bpm' must be a number between 20 and 999.");
			}
			auto& bridge = hx_link_for_session (session, loop);
			bridge.set_tempo (*bpm_opt);
			hx_apply_link_tempo (session, *bpm_opt);
			return hx_result (id, "Ableton Link tempo updated", hx_link_state_json (session, loop));
		});
	} else if (tool_name == "link_set_start_stop_sync") {
		response = hx_guarded (id, [&] () -> std::string {
			auto en_node = root.get_child_optional ("params.arguments.enabled");
			if (!en_node || (en_node->data () != "true" && en_node->data () != "false")) {
				return jsonrpc_error (id, -32602, "Argument 'enabled' must be a boolean (true or false).");
			}
			const bool en = (en_node->data () == "true");
			auto& bridge = hx_link_for_session (session, loop);
			bridge.set_start_stop_sync_enabled (en);
			return hx_result (id, en ? "Ableton Link Start/Stop Sync enabled" : "Ableton Link Start/Stop Sync disabled", hx_link_state_json (session, loop));
		});
	} else if (tool_name == "test_midi_send_raw" && std::getenv ("HYPNOMIX_TEST_MIDI_RAW") != nullptr) {
		response = hx_guarded (id, [&] () -> std::string {
			static std::atomic<uint64_t> raw_clock_gen { 0 };
			auto out_port = session.vkbd_output_port ();
			if (!out_port) {
				return jsonrpc_error (id, -32001, "Async MIDI output port not available.");
			}
			if (auto p_opt = get_optional_std<std::string> (root, "params.arguments.port")) {
				if (!p_opt->empty ()) {
					std::string err;
					std::string resolved = hxm_resolve_port (*p_opt, /*for_input=*/false, err);
					if (resolved.empty ()) {
						return jsonrpc_error (id, -32602, err);
					}
					if (!out_port->connected_to (resolved)) {
						out_port->disconnect_all ();
						if (out_port->connect (resolved) != 0) {
							return jsonrpc_error (id, -32001, "Could not connect raw MIDI output port.");
						}
					}
				}
			}
			const uint64_t my_gen = ++raw_clock_gen;
			size_t sent = 0;
			if (auto hex_opt = get_optional_std<std::string> (root, "params.arguments.hex")) {
				std::vector<uint8_t> bytes;
				std::istringstream iss (*hex_opt);
				std::string tok;
				while (iss >> tok) {
					bytes.push_back (static_cast<uint8_t> (std::stoul (tok, nullptr, 16)));
				}
				if (!bytes.empty ()) {
					out_port->write (bytes.data (), bytes.size (), 0);
					sent += bytes.size ();
				}
			}
			if (auto bpm_opt = get_optional_std<double> (root, "params.arguments.clock_bpm")) {
				const double bpm = std::clamp (*bpm_opt, 20.0, 300.0);
				const int dur_ms = std::clamp (static_cast<int> (get_optional_std<double> (root, "params.arguments.duration_ms").value_or (2000.0)), 50, 10000);
				std::thread ([out_port, bpm, dur_ms, my_gen] () {
					auto* eng = ARDOUR::AudioEngine::instance ();
					if (!eng) {
						return;
					}
					const double sr = (eng->sample_rate () > 0) ? static_cast<double> (eng->sample_rate ()) : 48000.0;
					const double step_samples = (sr * 60.0) / (bpm * 24.0);
					const ARDOUR::samplepos_t start_sample = eng->sample_time ();
					const ARDOUR::samplepos_t end_sample = start_sample + static_cast<ARDOUR::samplepos_t> (sr * dur_ms / 1000.0);
					const uint8_t f8 = 0xF8;
					double next_sample = static_cast<double> (start_sample);
					while (next_sample < static_cast<double> (end_sample) && raw_clock_gen.load () == my_gen) {
						while (eng->sample_time () < static_cast<ARDOUR::samplepos_t> (next_sample) && raw_clock_gen.load () == my_gen) {
							std::this_thread::sleep_for (std::chrono::milliseconds (2));
						}
						if (raw_clock_gen.load () != my_gen) {
							break;
						}
						out_port->write (&f8, 1, 0);
						next_sample += step_samples;
					}
				}).detach ();
			}
			return hx_result (id, "Raw MIDI sent", string_compose ("{\"sent\":%1}", sent));
		});
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix MIDI inputs and monitor ---- */


/* ==== Hypnomix audio I/O routing: io_list_hardware, track_get_io, track_connect_input,
 * track_disconnect_input, route_connect_output, route_disconnect_output, route_set_output_auto,
 * tracks_from_inputs, track_set_monitoring ==== */

static std::vector<std::string>
hxio_hardware_ports (bool for_input)
{
	ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
	std::vector<std::string> ports, out;
	if (!ae || !ae->running ()) {
		return out;
	}
	ae->get_ports (std::string (), ARDOUR::DataType::AUDIO, for_input ? ARDOUR::IsOutput : ARDOUR::IsInput, ports);
	for (auto const& p : ports) {
		if (ae->port_is_physical (p)) {
			out.push_back (p);
		}
	}
	return out;
}

static std::string
hxio_resolve_audio_port (std::string const& given, bool for_input, std::string& err)
{
	ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
	if (!ae || !ae->running ()) {
		err = "The audio engine is not running";
		return std::string ();
	}
	std::vector<std::string> all;
	ae->get_ports (std::string (), ARDOUR::DataType::AUDIO, for_input ? ARDOUR::IsOutput : ARDOUR::IsInput, all);
	for (auto const& p : all) {
		if (p == given) {
			return p;
		}
	}
	std::vector<std::string> hw = hxio_hardware_ports (for_input);
	std::vector<std::string> hits;
	for (auto const& p : hw) {
		if (ae->get_pretty_name_by_name (p) == given || ae->get_hardware_port_name_by_name (p) == given || ae->short_port_name_from_port_name (p) == given) {
			hits.push_back (p);
		}
	}
	if (hits.size () == 1) {
		return hits[0];
	}
	err = hits.empty () ? std::string ("No ") + (for_input ? "audio input" : "audio output") + " port named '" + given + "' (see io_list_hardware)"
	                    : "More than one port is called '" + given + "': give its full name from io_list_hardware";
	return std::string ();
}

static std::string
hxio_io_channels_json (std::shared_ptr<ARDOUR::IO> const& io)
{
	std::ostringstream ss;
	ss << "[";
	if (io) {
		const uint32_t n = io->n_ports ().n_audio ();
		for (uint32_t i = 0; i < n; ++i) {
			ss << (i ? "," : "") << hxm_str_list (hxm_connections (io->ports ()->port (ARDOUR::DataType::AUDIO, i)));
		}
	}
	ss << "]";
	return ss.str ();
}

static std::string
hxio_list_hardware (PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "direction" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string dir = hx_arg_string (root, { "direction" }).value_or ("input");
	if (dir != "input" && dir != "output") {
		return jsonrpc_error (id, -32602, "direction must be input or output");
	}
	const bool for_input = (dir == "input");
	return hx_run_on_ui (loop, id, 10000, [for_input, dir, id] () -> std::string {
		ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
		if (!ae || !ae->running ()) {
			return jsonrpc_error (id, -32000, "The audio engine is not running");
		}
		std::vector<std::string> hw = hxio_hardware_ports (for_input);
		std::ostringstream ss;
		ss << "{\"backend\":\"" << json_escape (ae->current_backend_name ()) << "\",\"direction\":\"" << dir << "\",\"ports\":[";
		for (size_t i = 0; i < hw.size (); ++i) {
			ss << (i ? "," : "") << "{\"port\":\"" << json_escape (hw[i]) << "\",\"pretty_name\":\""
			   << json_escape (ae->get_pretty_name_by_name (hw[i])) << "\",\"channel\":" << i << "}";
		}
		ss << "]}";
		return hx_result (id, string_compose ("%1 hardware audio %2 port(s)", hw.size (), dir), ss.str ());
	});
}

static std::string
hxio_track_get_io (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId", "route_id", "routeId", "id" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string tid = hx_arg_string (root, { "track_id", "trackId", "route_id", "routeId", "id" }).value_or ("");
	if (tid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	if (!is_decimal_pbd_id_string (tid)) {
		return jsonrpc_error (id, -32602, "track_id must be a decimal id string (from tracks_list)");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, tid, id] () -> std::string {
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, tid);
		if (!r) {
			return jsonrpc_error (id, -32602, "track_id is not a track or bus in this session");
		}
		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (r->id ().to_s ()) << "\",\"name\":\"" << json_escape (r->name ())
		   << "\",\"inputs\":" << hxio_io_channels_json (r->input ()) << ",\"outputs\":" << hxio_io_channels_json (r->output ()) << "}";
		return hx_result (id, r->name () + " audio I/O", ss.str ());
	});
}

/* True when route 'a' feeds route 'b' through the actual port connections (any depth). */
static bool
hxio_feeds (std::shared_ptr<ARDOUR::RouteList const> const& rl, std::shared_ptr<ARDOUR::Route> const& a,
            std::shared_ptr<ARDOUR::Route> const& b, std::set<ARDOUR::Route*>& seen)
{
	if (!seen.insert (a.get ()).second) {
		return false;
	}
	for (auto const& n : *rl) {
		if (n != a && a->output () && n->input () && a->output ()->connected_to (n->input ())) {
			if (n == b || hxio_feeds (rl, n, b, seen)) {
				return true;
			}
		}
	}
	return false;
}

/* True when connecting route r's output to the input port 'dest' would make r feed itself
 * (dest belongs to r, or to a route that already feeds r). Hardware ports never do. */
static bool
hxio_output_would_loop (ARDOUR::Session& sess, std::shared_ptr<ARDOUR::Route> const& r, std::string const& dest)
{
	std::shared_ptr<ARDOUR::RouteList const> rl = sess.get_routes ();
	for (auto const& d : *rl) {
		const uint32_t n = d->input () ? d->input ()->n_ports ().n_audio () : 0;
		for (uint32_t i = 0; i < n; ++i) {
			std::shared_ptr<ARDOUR::Port> p = d->input ()->ports ()->port (ARDOUR::DataType::AUDIO, i);
			if (p && (p->name () == dest || ARDOUR::AudioEngine::instance ()->make_port_name_non_relative (p->name ()) == dest)) {
				std::set<ARDOUR::Route*> seen;
				return d == r || hxio_feeds (rl, d, r, seen);
			}
		}
	}
	return false;
}

/* True when connecting route r's input to the output port 'src' would make r feed itself
 * (src belongs to r, or to a route that r already feeds). Hardware ports never do. */
static bool
hxio_input_would_loop (ARDOUR::Session& sess, std::shared_ptr<ARDOUR::Route> const& r, std::string const& src)
{
	std::shared_ptr<ARDOUR::RouteList const> rl = sess.get_routes ();
	for (auto const& s : *rl) {
		const uint32_t n = s->output () ? s->output ()->n_ports ().n_audio () : 0;
		for (uint32_t i = 0; i < n; ++i) {
			std::shared_ptr<ARDOUR::Port> p = s->output ()->ports ()->port (ARDOUR::DataType::AUDIO, i);
			if (p && (p->name () == src || ARDOUR::AudioEngine::instance ()->make_port_name_non_relative (p->name ()) == src)) {
				std::set<ARDOUR::Route*> seen;
				return s == r || hxio_feeds (rl, r, s, seen);
			}
		}
	}
	return false;
}

static std::string
hxio_route_port_conn (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id, bool is_input, bool connect)
{
	std::string bad;
	const char* id_key = is_input ? "track_id" : "route_id";
	if (connect ? hx2_unknown_args (root, { "track_id", "trackId", "route_id", "routeId", "id", "channel", "port", "exclusive" }, bad)
	            : hx2_unknown_args (root, { "track_id", "trackId", "route_id", "routeId", "id", "channel", "port" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string rid = hx_arg_string (root, { "track_id", "trackId", "route_id", "routeId", "id" }).value_or ("");
	if (rid.empty ()) {
		return jsonrpc_error (id, -32602, std::string ("Missing ") + id_key);
	}
	if (!is_decimal_pbd_id_string (rid)) {
		return jsonrpc_error (id, -32602, std::string (id_key) + " must be a decimal id string (from tracks_list)");
	}
	const int64_t ch_in = root.get<int64_t> ("params.arguments.channel", 0);
	if (ch_in < 0 || ch_in > 1024) {
		return jsonrpc_error (id, -32602, "channel must be >= 0");
	}
	const uint32_t ch = static_cast<uint32_t> (ch_in);
	const std::optional<std::string> given = hx_arg_string (root, { "port" });
	if (connect && (!given || given->empty ())) {
		return jsonrpc_error (id, -32602, "Missing port");
	}
	std::optional<bool> excl;
	if (!hxm_tristate (root, { "exclusive" }, excl)) {
		return jsonrpc_error (id, -32602, "exclusive must be true or false");
	}
	const bool        exclusive = excl.value_or (false);
	ARDOUR::Session*  sess      = &session;
	const std::string want      = given.value_or ("");
	return hx_run_on_ui (loop, id, 10000, [sess, rid, ch, want, exclusive, is_input, connect, id_key, id] () -> std::string {
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, rid);
		if (!r) {
			return jsonrpc_error (id, -32602, std::string (id_key) + " is not a track or bus in this session");
		}
		std::shared_ptr<ARDOUR::IO> io = is_input ? r->input () : r->output ();
		if (!io || ch >= io->n_ports ().n_audio ()) {
			return jsonrpc_error (id, -32602, is_input ? "That track has no audio input on that channel" : "That route has no audio output on that channel");
		}
		std::shared_ptr<ARDOUR::Port> ap = io->ports ()->port (ARDOUR::DataType::AUDIO, ch);
		if (!ap) {
			return jsonrpc_error (id, -32602, "Audio port not found on that channel");
		}
		std::string name;
		if (!want.empty ()) {
			std::string err;
			name = hxio_resolve_audio_port (want, is_input, err);
			if (name.empty ()) {
				if (!connect && ap->connected_to (want)) {
					name = want;
				} else {
					return jsonrpc_error (id, -32602, err);
				}
			}
		}
		if (connect && !is_input && !name.empty () && hxio_output_would_loop (*sess, r, name)) {
			return jsonrpc_error (id, -32602, "That connection would create a feedback loop (the destination already feeds this route)");
		}
		if (connect && is_input && !name.empty () && hxio_input_would_loop (*sess, r, name)) {
			return jsonrpc_error (id, -32602, "That connection would create a feedback loop (this track already feeds the source)");
		}
		const std::vector<std::string> before = hxm_connections (ap);
		int rv = 0;
		if (connect) {
			if (exclusive) {
				for (auto const& c : before) {
					if (c != name) {
						rv |= io->disconnect (ap, c);
					}
				}
			}
			if (!ap->connected_to (name)) {
				rv |= io->connect (ap, name);
			}
		} else if (!name.empty ()) {
			if (ap->connected_to (name)) {
				rv |= io->disconnect (ap, name);
			}
		} else {
			for (auto const& c : before) {
				rv |= io->disconnect (ap, c);
			}
		}
		const std::vector<std::string> after = hxm_connections (ap);
		if (rv) {
			return jsonrpc_error (id, -32000, "The engine refused the connection change (now connected to: " + (after.empty () ? std::string ("nothing") : after[0]) + ")");
		}
		std::ostringstream ss;
		ss << "{\"" << (is_input ? "trackId" : "routeId") << "\":\"" << json_escape (r->id ().to_s ()) << "\",\"name\":\"" << json_escape (r->name ())
		   << "\",\"channel\":" << ch << ",\"" << (is_input ? "inputPort" : "outputPort") << "\":\"" << json_escape (ap->name ())
		   << "\",\"changed\":" << (before != after ? "true" : "false") << ",\"previous\":" << hxm_str_list (before)
		   << ",\"connections\":" << hxm_str_list (after) << "}";
		const std::string kind = is_input ? "audio input" : "audio output";
		return hx_result (id, after.empty () ? r->name () + "'s " + kind + " is connected to nothing" : r->name () + "'s " + kind + ": " + after[0], ss.str ());
	});
}

static std::string
hxio_route_set_output_auto (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "route_id", "routeId", "track_id", "trackId", "id" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string rid = hx_arg_string (root, { "route_id", "routeId", "track_id", "trackId", "id" }).value_or ("");
	if (rid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing route_id");
	}
	if (!is_decimal_pbd_id_string (rid)) {
		return jsonrpc_error (id, -32602, "route_id must be a decimal id string (from tracks_list)");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, rid, id] () -> std::string {
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, rid);
		if (!r || !r->output ()) {
			return jsonrpc_error (id, -32602, "route_id is not a track or bus in this session");
		}
		std::shared_ptr<ARDOUR::IO> out = r->output ();
		const uint32_t n_out = out->n_ports ().n_audio ();
		if (r != sess->master_out () && sess->master_out () && [&] () { std::set<ARDOUR::Route*> seen; return hxio_feeds (sess->get_routes (), sess->master_out (), r, seen); } ()) {
			return jsonrpc_error (id, -32602, "Sending this route to the master bus would create a feedback loop (the master bus already feeds it)");
		}
		for (uint32_t i = 0; i < n_out; ++i) {
			std::shared_ptr<ARDOUR::Port> p = out->ports ()->port (ARDOUR::DataType::AUDIO, i);
			for (auto const& c : hxm_connections (p)) {
				out->disconnect (p, c);
			}
		}
		if (r == sess->master_out ()) {
			std::vector<std::string> hw = hxio_hardware_ports (false);
			for (uint32_t i = 0; i < n_out && i < hw.size (); ++i) {
				out->connect (out->ports ()->port (ARDOUR::DataType::AUDIO, i), hw[i]);
			}
		} else if (sess->master_out () && sess->master_out ()->input ()) {
			std::shared_ptr<ARDOUR::IO> min = sess->master_out ()->input ();
			const uint32_t n_min = min->n_ports ().n_audio ();
			if (n_min > 0) {
				for (uint32_t i = 0; i < n_out; ++i) {
					std::shared_ptr<ARDOUR::Port> dst = min->ports ()->port (ARDOUR::DataType::AUDIO, i % n_min);
					if (dst) {
						out->connect (out->ports ()->port (ARDOUR::DataType::AUDIO, i), dst->name ());
					}
				}
			}
		}
		std::ostringstream ss;
		ss << "{\"routeId\":\"" << json_escape (r->id ().to_s ()) << "\",\"name\":\"" << json_escape (r->name ())
		   << "\",\"outputs\":" << hxio_io_channels_json (out) << "}";
		return hx_result (id, r->name () + " output restored to default", ss.str ());
	});
}

struct HxRemoveRoutesUndoCommand : public PBD::Command {
	ARDOUR::Session&         _sess;
	std::vector<std::string> _ids;
	HxRemoveRoutesUndoCommand (ARDOUR::Session& s, std::vector<std::string> ids)
		: PBD::Command ("tracks from inputs"), _sess (s), _ids (std::move (ids)) {}
	void operator() () override {}
	void undo () override {
		std::shared_ptr<ARDOUR::RouteList> rl (new ARDOUR::RouteList);
		for (auto const& id : _ids) {
			if (auto r = route_by_mcp_id (_sess, id)) {
				rl->push_back (r);
			}
		}
		if (!rl->empty ()) {
			_sess.remove_routes (rl);
		}
	}
	XMLNode& get_state () const override { return *new XMLNode ("HxRemoveRoutesUndoCommand"); }
};

static std::string
hxio_tracks_from_inputs (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "ports", "mono", "name_prefix", "namePrefix" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const pt::ptree* ports_node = hx_arg_node (root, { "ports" });
	if (!ports_node) {
		return jsonrpc_error (id, -32602, "Missing ports");
	}
	std::vector<std::string> raw_ports;
	for (auto const& item : *ports_node) {
		std::string p = item.second.get_value<std::string> ("");
		if (!p.empty ()) {
			raw_ports.push_back (p);
		}
	}
	if (raw_ports.empty ()) {
		return jsonrpc_error (id, -32602, "ports must be a non-empty array of port names");
	}
	std::optional<bool> mono_opt;
	if (!hxm_tristate (root, { "mono" }, mono_opt)) {
		return jsonrpc_error (id, -32602, "mono must be true or false");
	}
	const bool mono = mono_opt.value_or (true);
	const std::string prefix = hx_arg_string (root, { "name_prefix", "namePrefix" }).value_or ("");
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 15000, [sess, raw_ports, mono, prefix, id] () -> std::string {
		ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
		if (!ae || !ae->running ()) {
			return jsonrpc_error (id, -32000, "The audio engine is not running");
		}
		std::vector<std::string> resolved;
		for (auto const& rp : raw_ports) {
			std::string err;
			std::string full = hxio_resolve_audio_port (rp, true, err);
			if (full.empty ()) {
				return jsonrpc_error (id, -32602, err);
			}
			resolved.push_back (full);
		}
		const size_t step = mono ? 1 : 2;
		const size_t n_tracks = (resolved.size () + step - 1) / step;
		std::vector<std::string> track_ids;
		std::ostringstream tracks_ss;
		tracks_ss << "[";
		sess->begin_reversible_command ("tracks from inputs");
		for (size_t i = 0; i < n_tracks; ++i) {
			const std::string& p0 = resolved[i * step];
			const std::string pretty = ae->get_pretty_name_by_name (p0);
			std::string tname = pretty.empty () ? string_compose ("Input %1", i + 1) : pretty;
			if (!prefix.empty ()) {
				tname = prefix + " " + tname;
			}
			const int in_ch = (mono || (i * step + 1 >= resolved.size ())) ? 1 : 2;
			std::list<std::shared_ptr<ARDOUR::AudioTrack>> created = sess->new_audio_track (
			    in_ch, 2, std::shared_ptr<ARDOUR::RouteGroup> (), 1, tname,
			    ARDOUR::PresentationInfo::max_order, ARDOUR::Normal, false, false);
			if (created.empty () || !created.front ()) {
				sess->commit_reversible_command ();
				return jsonrpc_error (id, -32000, "Failed to create audio track");
			}
			std::shared_ptr<ARDOUR::AudioTrack> tr = created.front ();
			/* Disconnect any auto-connected inputs and wire 1:1 to requested hardware input(s) */
			std::vector<std::string> assigned;
			for (int ch = 0; ch < in_ch; ++ch) {
				std::shared_ptr<ARDOUR::Port> ap = tr->input ()->ports ()->port (ARDOUR::DataType::AUDIO, ch);
				if (ap) {
					for (auto const& c : hxm_connections (ap)) {
						tr->input ()->disconnect (ap, c);
					}
					const std::string& src = resolved[i * step + ch];
					tr->input ()->connect (ap, src);
					assigned.push_back (src);
				}
			}
			track_ids.push_back (tr->id ().to_s ());
			tracks_ss << (i ? "," : "") << "{\"id\":\"" << json_escape (tr->id ().to_s ()) << "\",\"name\":\""
			          << json_escape (tr->name ()) << "\",\"ports\":" << hxm_str_list (assigned) << "}";
		}
		sess->add_command (new HxRemoveRoutesUndoCommand (*sess, track_ids));
		sess->commit_reversible_command ();
		tracks_ss << "]";
		std::ostringstream ss;
		ss << "{\"trackIds\":" << hxm_str_list (track_ids) << ",\"tracks\":" << tracks_ss.str () << "}";
		return hx_result (id, string_compose ("Created %1 track(s) from inputs", track_ids.size ()), ss.str ());
	});
}

static std::string
hxio_track_set_monitoring (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId", "id", "mode" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string tid = hx_arg_string (root, { "track_id", "trackId", "id" }).value_or ("");
	if (tid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	if (!is_decimal_pbd_id_string (tid)) {
		return jsonrpc_error (id, -32602, "track_id must be a decimal id string (from tracks_list)");
	}
	const std::string mode = hx_arg_string (root, { "mode" }).value_or ("");
	ARDOUR::MonitorChoice choice = ARDOUR::MonitorAuto;
	if (mode == "auto") {
		choice = ARDOUR::MonitorAuto;
	} else if (mode == "input") {
		choice = ARDOUR::MonitorInput;
	} else if (mode == "disk") {
		choice = ARDOUR::MonitorDisk;
	} else {
		return jsonrpc_error (id, -32602, "mode must be auto, input or disk");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, tid, mode, choice, id] () -> std::string {
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, tid);
		if (!r) {
			return jsonrpc_error (id, -32602, "track_id is not a track or bus in this session");
		}
		std::shared_ptr<ARDOUR::MonitorControl> mc = r->monitoring_control ();
		if (!mc) {
			return jsonrpc_error (id, -32602, "That route has no monitoring control");
		}
		sess->set_control (mc, static_cast<double> (choice), PBD::Controllable::NoGroup);
		for (int i = 0; i < 40 && mc->monitoring_choice () != choice; ++i) {
			std::this_thread::sleep_for (std::chrono::milliseconds (5));
		}
		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (r->id ().to_s ()) << "\",\"name\":\"" << json_escape (r->name ())
		   << "\",\"monitoring\":\"" << mode << "\"}";
		return hx_result (id, r->name () + " monitoring set to " + mode, ss.str ());
	});
}

static bool
dispatch_hxio_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "io_list_hardware" || tool_name == "io/list_hardware") {
		response = hx_guarded (id, [&] () { return hxio_list_hardware (loop, root, id); });
	} else if (tool_name == "track_get_io" || tool_name == "track/get_io") {
		response = hx_guarded (id, [&] () { return hxio_track_get_io (session, loop, root, id); });
	} else if (tool_name == "track_connect_input" || tool_name == "track/connect_input") {
		response = hx_guarded (id, [&] () { return hxio_route_port_conn (session, loop, root, id, true, true); });
	} else if (tool_name == "track_disconnect_input" || tool_name == "track/disconnect_input") {
		response = hx_guarded (id, [&] () { return hxio_route_port_conn (session, loop, root, id, true, false); });
	} else if (tool_name == "route_connect_output" || tool_name == "route/connect_output") {
		response = hx_guarded (id, [&] () { return hxio_route_port_conn (session, loop, root, id, false, true); });
	} else if (tool_name == "route_disconnect_output" || tool_name == "route/disconnect_output") {
		response = hx_guarded (id, [&] () { return hxio_route_port_conn (session, loop, root, id, false, false); });
	} else if (tool_name == "route_set_output_auto" || tool_name == "route/set_output_auto") {
		response = hx_guarded (id, [&] () { return hxio_route_set_output_auto (session, loop, root, id); });
	} else if (tool_name == "tracks_from_inputs" || tool_name == "tracks/from_inputs") {
		response = hx_guarded (id, [&] () { return hxio_tracks_from_inputs (session, loop, root, id); });
	} else if (tool_name == "track_set_monitoring" || tool_name == "track/set_monitoring") {
		response = hx_guarded (id, [&] () { return hxio_track_set_monitoring (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix audio I/O routing ---- */


/* Set a control value over MCP, routing through start_touch/stop_touch when
 * rolling in Touch mode so fader/control rides are recorded and released
 * cleanly after a short inactivity window (or immediately on transport stop). */
static void
hx_auto_touch_set_value (ARDOUR::Session& session, std::shared_ptr<ARDOUR::AutomationControl> ctl, double val, PBD::Controllable::GroupControlDisposition gcd = PBD::Controllable::NoGroup)
{
	if (!ctl) {
		return;
	}
	if (ctl->alist () && ctl->alist ()->automation_state () == ARDOUR::Touch && session.transport_rolling ()) {
		if (!ctl->touching ()) {
			ctl->start_touch (Temporal::timepos_t (session.transport_sample ()));
		}
		struct HxTouchEntry {
			std::weak_ptr<ARDOUR::AutomationControl> ctl;
			std::chrono::steady_clock::time_point    deadline;
		};
		static std::mutex                                     touch_mu;
		static std::map<ARDOUR::AutomationControl*, HxTouchEntry> touch_map;
		static bool                                           timer_running = false;
		const auto                                            until         = std::chrono::steady_clock::now () + std::chrono::milliseconds (400);
		bool                                                  start_timer   = false;
		{
			std::lock_guard<std::mutex> lk (touch_mu);
			touch_map[ctl.get ()] = HxTouchEntry { ctl, until };
			if (!timer_running) {
				timer_running = true;
				start_timer   = true;
			}
		}
		if (start_timer) {
			Glib::signal_timeout ().connect ([] () -> bool {
				std::vector<std::shared_ptr<ARDOUR::AutomationControl>> expired;
				bool                                                    keep = false;
				{
					std::lock_guard<std::mutex> lk (touch_mu);
					const auto                  now = std::chrono::steady_clock::now ();
					for (auto it = touch_map.begin (); it != touch_map.end (); ) {
						if (now >= it->second.deadline) {
							if (auto c = it->second.ctl.lock ()) {
								expired.push_back (c);
							}
							it = touch_map.erase (it);
						} else {
							++it;
						}
					}
					keep = !touch_map.empty ();
					if (!keep) {
						timer_running = false;
					}
				}
				for (auto& c : expired) {
					if (c->touching ()) {
						c->stop_touch (Temporal::timepos_t (c->session ().transport_sample ()));
					}
				}
				return keep;
			}, 100);
		}
	}
	ctl->set_value (val, gcd);
}

/* ==== Hypnomix MPE: track_get_mpe (read only), track_set_mpe (changes the track; undoable) ====
 * (ardour/mpe.h, MidiTrack::set_mpe; kept in one block so merges with other Hypnomix tool blocks stay easy) */

static std::string
hx_mpe_channel_mode_name (ARDOUR::ChannelMode m)
{
	switch (m) {
	case ARDOUR::FilterChannels:
		return "filter";
	case ARDOUR::ForceChannel:
		return "force";
	default:
		return "all";
	}
}

static std::string
hx_mpe_json (const std::shared_ptr<ARDOUR::MidiTrack>& mt)
{
	const ARDOUR::MPEConfig c = mt->mpe ();
	std::ostringstream      ss;
	ss << "{\"trackId\":\"" << json_escape (mt->id ().to_s ()) << "\",\"name\":\"" << json_escape (mt->name ()) << "\""
	   << ",\"on\":" << (c.on () ? "true" : "false")
	   << ",\"zone\":\"" << ARDOUR::MPEConfig::zone_name (c.zone) << "\"";
	if (c.on ()) {
		ss << ",\"members\":" << (int)c.members << ",\"memberBendRange\":" << (int)c.member_range
		   << ",\"globalBendRange\":" << (int)c.global_range << ",\"globalChannel\":" << (int)c.global_channel () + 1
		   << ",\"memberChannels\":[";
		for (int i = 0; i < c.members; ++i) {
			ss << (i ? "," : "") << (int)c.member_channel (i) + 1;
		}
		ss << "]";
	} else {
		ss << ",\"members\":null,\"memberBendRange\":null,\"globalBendRange\":null,\"globalChannel\":null,\"memberChannels\":[]";
	}
	ss << ",\"playbackChannelMode\":\"" << hx_mpe_channel_mode_name (mt->get_playback_channel_mode ()) << "\""
	   << ",\"captureChannelMode\":\"" << hx_mpe_channel_mode_name (mt->get_capture_channel_mode ()) << "\""
	   << ",\"recordedSetupFiltered\":" << (mt->playback_filter ().drop_mpe_setup () ? "true" : "false")
	   << ",\"setupsSent\":" << mt->mpe_setups_sent ();

	std::string  pname, ptype;
	const int    sup = mt->mpe_instrument_support (pname, ptype);
	if (pname.empty ()) {
		ss << ",\"instrument\":null";
	} else {
		std::string hint;
		if (sup == 1) {
			hint = "The Audio Unit says it supports MPE. It may still need its own MPE switch turned on.";
		} else if (sup == 0) {
			hint = "The Audio Unit says it does not support MPE: per-note bend, pressure and slide may be ignored or applied to every note.";
		} else if (ptype == "AU") {
			hint = "The Audio Unit did not answer whether it supports MPE.";
		} else {
			hint = "Only an Audio Unit can be asked whether it supports MPE; check the instrument's own MPE setting.";
		}
		ss << ",\"instrument\":{\"name\":\"" << json_escape (pname) << "\",\"type\":\"" << json_escape (ptype) << "\""
		   << ",\"supportsMpe\":" << (sup == 1 ? "true" : (sup == 0 ? "false" : "null"))
		   << ",\"hint\":\"" << json_escape (hint) << "\"}";
	}
	ss << "}";
	return ss.str ();
}

static std::shared_ptr<ARDOUR::MidiTrack>
hx_mpe_track (ARDOUR::Session& session, const pt::ptree& root, std::string& err)
{
	const std::string rid = hx_arg_string (root, { "track_id" }).value_or ("");
	if (rid.empty ()) {
		err = "Missing track_id";
		return std::shared_ptr<ARDOUR::MidiTrack> ();
	}
	std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (session, rid);
	if (!r) {
		err = "Track not found (track_id must be a route id from tracks_list)";
		return std::shared_ptr<ARDOUR::MidiTrack> ();
	}
	std::shared_ptr<ARDOUR::MidiTrack> mt = std::dynamic_pointer_cast<ARDOUR::MidiTrack> (r);
	if (!mt) {
		err = "MPE is a MIDI track setting: this route is not a MIDI track";
	}
	return mt;
}

/* an optional whole number in [lo, hi]; false (and err) if present but not one */
static bool
hx_mpe_int_arg (const pt::ptree& root, const char* key, int lo, int hi, std::optional<int>& out, std::string& err)
{
	std::optional<double> v;
	if (!hx_arg_number (root, { key }, v)) {
		err = std::string (key) + " must be a number";
		return false;
	}
	out = std::nullopt;
	if (!v) {
		return true;
	}
	if (*v != std::floor (*v) || *v < lo || *v > hi) {
		err = string_compose ("%1 must be a whole number from %2 to %3", key, lo, hi);
		return false;
	}
	out = (int)*v;
	return true;
}

static bool
hx_mpe_bool_arg (const pt::ptree& root, const char* key, bool dflt, bool& out, std::string& err)
{
	const pt::ptree* n = hx_arg_node (root, { key });
	out                = dflt;
	if (!n) {
		return true;
	}
	if (!n->empty () || (n->data () != "true" && n->data () != "false")) {
		err = std::string (key) + " must be true or false";
		return false;
	}
	out = n->data () == "true";
	return true;
}

static std::string
hx_mpe_get (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, root, id] () -> std::string {
		std::string                         err;
		std::shared_ptr<ARDOUR::MidiTrack> mt = hx_mpe_track (*sess, root, err);
		if (!mt) {
			return jsonrpc_error (id, -32602, err);
		}
		const ARDOUR::MPEConfig c = mt->mpe ();
		return hx_result (id, c.on () ? string_compose ("MPE is on (%1 zone, %2 members)", ARDOUR::MPEConfig::zone_name (c.zone), (int)c.members) : std::string ("MPE is off"), hx_mpe_json (mt));
	});
}

static std::string
hx_mpe_set (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "zone", "members", "member_bend_range", "global_bend_range", "clear_channel_filter", "resend" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::optional<std::string> zs = hx_arg_string (root, { "zone" });
	ARDOUR::MPEConfig::Zone          zone;
	if (!zs || !ARDOUR::MPEConfig::zone_from_name (*zs, zone)) {
		return jsonrpc_error (id, -32602, "zone must be \"off\", \"lower\" or \"upper\"");
	}
	std::string        err;
	std::optional<int> members, mrange, grange;
	bool               clear = false, resend = false;
	if (!hx_mpe_int_arg (root, "members", 1, 15, members, err) || !hx_mpe_int_arg (root, "member_bend_range", 0, 96, mrange, err) ||
	    !hx_mpe_int_arg (root, "global_bend_range", 0, 96, grange, err) || !hx_mpe_bool_arg (root, "clear_channel_filter", false, clear, err) ||
	    !hx_mpe_bool_arg (root, "resend", false, resend, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	if (zone == ARDOUR::MPEConfig::Off && (members || mrange || grange)) {
		return jsonrpc_error (id, -32602, "members and the bend ranges go with zone lower or upper, not off");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, root, id, zone, members, mrange, grange, clear, resend] () -> std::string {
		std::string                         err;
		std::shared_ptr<ARDOUR::MidiTrack> mt = hx_mpe_track (*sess, root, err);
		if (!mt) {
			return jsonrpc_error (id, -32602, err);
		}
		const ARDOUR::MPEConfig before = mt->mpe ();
		ARDOUR::MPEConfig       after  = before.on () ? before : ARDOUR::MPEConfig ();
		after.zone                     = zone;
		if (members) { after.members = (uint8_t)*members; }
		if (mrange) { after.member_range = (uint8_t)*mrange; }
		if (grange) { after.global_range = (uint8_t)*grange; }
		if (!after.on ()) {
			after = ARDOUR::MPEConfig ();
		}

		ARDOUR::MidiTrackMpeCommand::Modes modes;
		modes.playback_mode      = mt->get_playback_channel_mode ();
		modes.playback_mask      = mt->get_playback_channel_mask ();
		modes.capture_mode       = mt->get_capture_channel_mode ();
		modes.capture_mask       = mt->get_capture_channel_mask ();
		const bool modes_cleared = after.on () && (modes.playback_mode != ARDOUR::AllChannels || modes.capture_mode != ARDOUR::AllChannels);

		bool changed = false;
		if (after != before) {
			const std::string why = mt->set_mpe (after, clear);
			if (!why.empty ()) {
				return jsonrpc_error (id, -32602, "MPE not changed: " + why);
			}
			changed = true;
			sess->begin_reversible_command ("set MPE");
			sess->add_command (new ARDOUR::MidiTrackMpeCommand (mt, before, after, modes, modes_cleared));
			sess->commit_reversible_command ();
		} else if (resend) {
			mt->mpe_send_setup ();
		}

		std::string st = hx_mpe_json (mt);
		st.insert (st.size () - 1, std::string (",\"changed\":") + (changed ? "true" : "false") + ",\"channelModesCleared\":" + (changed && modes_cleared ? "true" : "false") +
		                               ",\"setupQueued\":" + ((after.on () && (changed || resend)) ? "true" : "false") + ",\"undoable\":" + (changed ? "true" : "false"));
		return hx_result (id, changed ? (after.on () ? "MPE set; the setup is sent to the instrument" : "MPE off") : (resend && after.on () ? "MPE unchanged; the setup is sent again" : "MPE unchanged"), st);
	});
}

static bool
dispatch_hx_mpe_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "track/get_mpe") {
		response = hx_guarded (id, [&] () { return hx_mpe_get (session, loop, root, id); });
	} else if (tool_name == "track/set_mpe") {
		response = hx_guarded (id, [&] () { return hx_mpe_set (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix MPE ---- */

/* ==== Hypnomix automation (LIVE_GAPS #13): automation_list, automation_get, automation_write, automation_clear,
 * automation_set_state. One block with its own dispatcher (dispatch_hx_auto_tool_call). Writes and clears are one
 * undo step each (a MementoCommand on the AutomationList, as the editor's automation lines use); a state change on
 * its own is not an undo step (as in the editor). ==== */

static const double hx_auto_floor_db     = -90.0; /* silence counts as this in the slope check and the S-curves */
static const double hx_auto_max_db_per_s = 7.0;   /* steepest gain-like move allowed without force */

struct HxAuto {
	std::string                                control; /* the id the other automation tools take */
	std::string                                kind;    /* gain, trim, pan_azimuth, pan_width, mute, send, plugin */
	std::string                                name;
	std::shared_ptr<ARDOUR::AutomationControl> ctl;
	std::string                                processor_id;
	std::string                                processor_name;
	int                                        plugin_index = -1;
	int                                        param_index  = -1;
	uint32_t                                   control_id   = 0;
	int                                        send_index   = -1;
	std::string                                target_id, target_name;
};

static bool
hx_auto_db_kind (const std::string& k)
{
	return k == "gain" || k == "trim" || k == "send";
}

static const char*
hx_auto_state_name (ARDOUR::AutoState s)
{
	switch (s) {
		case ARDOUR::Play:
			return "play";
		case ARDOUR::Write:
			return "write";
		case ARDOUR::Touch:
			return "touch";
		case ARDOUR::Latch:
			return "latch";
		default:
			return "manual";
	}
}

static bool
hx_auto_state_from_name (const std::string& s, ARDOUR::AutoState& out)
{
	if (s == "manual" || s == "off") {
		out = ARDOUR::Off;
	} else if (s == "play") {
		out = ARDOUR::Play;
	} else if (s == "write") {
		out = ARDOUR::Write;
	} else if (s == "touch") {
		out = ARDOUR::Touch;
	} else if (s == "latch") {
		out = ARDOUR::Latch;
	} else {
		return false;
	}
	return true;
}

static const char*
hx_auto_interp_name (Evoral::ControlList::InterpolationStyle s)
{
	switch (s) {
		case Evoral::ControlList::Discrete:
			return "discrete";
		case Evoral::ControlList::Logarithmic:
			return "logarithmic";
		case Evoral::ControlList::Exponential:
			return "fader";
		case Evoral::ControlList::Curved:
			return "curved";
		default:
			return "linear";
	}
}

static std::vector<HxAuto>
hx_auto_controls (const std::shared_ptr<ARDOUR::Route>& r)
{
	std::vector<HxAuto> v;
	auto add = [&v] (HxAuto a, std::shared_ptr<ARDOUR::AutomationControl> c) {
		if (!c || (c->flags () & PBD::Controllable::NotAutomatable) || !c->alist ()) {
			return;
		}
		a.ctl = c;
		v.push_back (a);
	};
	HxAuto a;
	a.control = a.kind = "gain";
	a.name             = "Fader";
	add (a, r->gain_control ());
	if (r->trim () && r->trim ()->active ()) {
		a.control = a.kind = "trim";
		a.name             = "Trim";
		add (a, r->trim_control ());
	}
	a.control = a.kind = "pan_azimuth";
	a.name             = "Pan";
	add (a, r->pan_azimuth_control ());
	a.control = a.kind = "pan_width";
	a.name             = "Width";
	add (a, r->pan_width_control ());
	a.control = a.kind = "mute";
	a.name             = "Mute";
	add (a, r->mute_control ());

	for (uint32_t i = 0;; ++i) {
		std::shared_ptr<ARDOUR::Processor> p = r->nth_send (i);
		if (!p) {
			break;
		}
		HxAuto s;
		s.kind           = "send";
		s.control        = "send:" + p->id ().to_s ();
		s.name           = "Send " + r->send_name (i);
		s.processor_id   = p->id ().to_s ();
		s.processor_name = r->send_name (i);
		s.send_index     = (int)i;
		if (std::shared_ptr<ARDOUR::InternalSend> is = std::dynamic_pointer_cast<ARDOUR::InternalSend> (p)) {
			if (std::shared_ptr<ARDOUR::Route> t = is->target_route ()) {
				s.target_id   = t->id ().to_s ();
				s.target_name = t->name ();
			}
		}
		add (s, r->send_level_controllable (i));
	}

	for (uint32_t n = 0;; ++n) {
		std::shared_ptr<ARDOUR::Processor> proc = r->nth_plugin (n);
		if (!proc) {
			break;
		}
		std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
		if (!pi || !pi->plugin ()) {
			continue;
		}
		std::shared_ptr<ARDOUR::Plugin> pip = pi->plugin ();
		for (uint32_t ppi = 0; ppi < pip->parameter_count (); ++ppi) {
			bool           ok  = false;
			const uint32_t cid = pip->nth_parameter (ppi, ok);
			if (!ok || !pip->parameter_is_input (cid) || !pip->parameter_is_control (cid)) {
				continue;
			}
			const Evoral::Parameter param (ARDOUR::PluginAutomation, 0, cid);
			const std::string       label = pip->describe_parameter (param);
			if (label == "hidden") {
				continue;
			}
			HxAuto p;
			p.kind           = "plugin";
			p.control        = "plugin:" + proc->id ().to_s () + ":" + std::to_string (ppi);
			p.name           = proc->display_name () + ": " + label;
			p.processor_id   = proc->id ().to_s ();
			p.processor_name = proc->display_name ();
			p.plugin_index   = (int)n;
			p.param_index    = (int)ppi;
			p.control_id     = cid;
			add (p, pi->automation_control (param));
		}
	}

	if (std::shared_ptr<ARDOUR::MacroBankProcessor> bank = ARDOUR::MacroBankProcessor::find_on_route (r)) {
		for (uint32_t i = 0; i < ARDOUR::MacroBankProcessor::NUM_MACROS; ++i) {
			std::shared_ptr<ARDOUR::MacroControl> mc = bank->macro (i);
			if (!mc) {
				continue;
			}
			HxAuto m;
			m.kind           = "macro";
			m.control        = "macro:" + std::to_string (i);
			m.name           = mc->macro_name ().empty () ? ("Macro " + std::to_string (i + 1)) : mc->macro_name ();
			m.processor_id   = bank->id ().to_s ();
			m.processor_name = bank->display_name ();
			add (m, mc);
		}
	}
	return v;
}

static bool
hx_auto_find (const std::shared_ptr<ARDOUR::Route>& r, const std::string& control, HxAuto& out, std::string& err)
{
	std::string want = control;
	if (want == "fader" || want == "volume") {
		want = "gain";
	} else if (want == "pan") {
		want = "pan_azimuth";
	} else if (want == "width") {
		want = "pan_width";
	}
	for (auto const& a : hx_auto_controls (r)) {
		if (a.control == want) {
			out = a;
			return true;
		}
	}
	if (want == "trim" || want == "pan_azimuth" || want == "pan_width" || want == "gain" || want == "mute") {
		err = "This route has no automatable " + want + " (automation_list shows what it has)";
	} else if (want.compare (0, 5, "send:") == 0 || want.compare (0, 7, "plugin:") == 0 || want.compare (0, 6, "macro:") == 0) {
		err = "No such control on this route: " + control + " (automation_list gives each send, plug-in parameter and macro control id)";
	} else {
		err = "control must be gain, trim, pan_azimuth, pan_width, mute, send:<id>, plugin:<id>:<parameter> or macro:<n> (from automation_list)";
	}
	return false;
}

/* natural unit <-> the list's internal value */
static double
hx_auto_natural (const HxAuto& a, double v)
{
	if (hx_auto_db_kind (a.kind)) {
		return v <= 1e-10 ? -std::numeric_limits<double>::infinity () : accurate_coefficient_to_dB (v);
	}
	if (a.kind == "pan_azimuth") {
		return 2.0 * v - 1.0;
	}
	return v;
}

/* natural for the slope check and S-curves (dB floored) */
static double
hx_auto_natural_floored (const HxAuto& a, double v)
{
	double n = hx_auto_natural (a, v);
	if (hx_auto_db_kind (a.kind) && !(n > hx_auto_floor_db)) {
		n = hx_auto_floor_db;
	}
	return n;
}

static std::string
hx_auto_num (double v, int prec = 6)
{
	if (!std::isfinite (v)) {
		return "null";
	}
	char buf[48];
	snprintf (buf, sizeof (buf), "%.*f", prec, v);
	return buf;
}

static std::string
hx_auto_natural_json (const HxAuto& a, double internal)
{
	return hx_auto_num (hx_auto_natural (a, internal), hx_auto_db_kind (a.kind) ? 3 : 6);
}

static std::string
hx_auto_unit (const HxAuto& a)
{
	if (hx_auto_db_kind (a.kind)) {
		return "dB";
	}
	if (a.kind == "pan_azimuth") {
		return "pan (-1 left .. 1 right)";
	}
	if (a.kind == "pan_width") {
		return "width (-1 .. 1, 1 = full stereo)";
	}
	if (a.kind == "mute") {
		return "toggle (0 or 1)";
	}
	if (a.kind == "macro") {
		return "normalized (0..1)";
	}
	return "plug-in value";
}


/* ---- end of Hypnomix macros ---- */

/* ==== Hypnomix latency: engine_get_latency, track_get_latency (read-only) ==== */

static double
hx_lat_samples_to_ms (double samples, uint32_t sample_rate)
{
	if (sample_rate == 0) {
		return 0.0;
	}
	return samples * 1000.0 / (double)sample_rate;
}

/* ==== Hypnomix macros (LIVE_GAPS #18): macro_list, macro_set, macro_map, macro_unmap
 *
 * Eight normalized (0..1) macro knobs per track backed by MacroBankProcessor / MacroControl.
 * Value, map and unmap changes are each one undo step via MacroBankCommand.
 * Each macro is also automatable through automation_list / automation_write as "macro:<n>". */

static std::shared_ptr<ARDOUR::Route>
hx_macro_route (ARDOUR::Session& session, const pt::ptree& root, std::string& err)
{
	std::optional<std::string> tid = hx_arg_string (root, { "track_id", "trackId" });
	if (!tid || tid->empty ()) {
		err = "track_id is required";
		return std::shared_ptr<ARDOUR::Route> ();
	}
	std::shared_ptr<ARDOUR::Route> r;
	if (is_decimal_pbd_id_string (*tid)) {
		r = session.route_by_id (PBD::ID (*tid));
	}
	if (!r) {
		r = session.route_by_name (*tid);
	}
	if (!r) {
		err = "Track not found: " + *tid;
	}
	return r;
}

static bool
hx_macro_opt_int (const pt::ptree& root, std::initializer_list<const char*> keys, int lo, int hi, std::optional<int>& out, std::string& err)
{
	out.reset ();
	boost::optional<const pt::ptree&> args = root.get_child_optional ("params.arguments");
	if (!args) {
		return true;
	}
	for (const char* k : keys) {
		boost::optional<const pt::ptree&> v = args->get_child_optional (k);
		if (!v) {
			continue;
		}
		std::string s = v->get_value<std::string> ();
		if (s.empty ()) {
			err = std::string (k) + " must be an integer";
			return false;
		}
		char* end = nullptr;
		long  n   = strtol (s.c_str (), &end, 10);
		if (!end || *end != '\0' || n < lo || n > hi) {
			err = string_compose ("%1 must be an integer in %2..%3", k, lo, hi);
			return false;
		}
		out = (int)n;
		return true;
	}
	return true;
}

static bool
hx_macro_opt_double (const pt::ptree& root, std::initializer_list<const char*> keys, std::optional<double>& out, std::string& err)
{
	out.reset ();
	boost::optional<const pt::ptree&> args = root.get_child_optional ("params.arguments");
	if (!args) {
		return true;
	}
	for (const char* k : keys) {
		boost::optional<const pt::ptree&> v = args->get_child_optional (k);
		if (!v) {
			continue;
		}
		std::string s = v->get_value<std::string> ();
		if (s.empty ()) {
			err = std::string (k) + " must be a number";
			return false;
		}
		char*  end = nullptr;
		double d   = strtod (s.c_str (), &end);
		if (!end || *end != '\0' || !std::isfinite (d)) {
			err = std::string (k) + " must be a finite number";
			return false;
		}
		out = d;
		return true;
	}
	return true;
}

static bool
hx_macro_opt_bool (const pt::ptree& root, std::initializer_list<const char*> keys, bool def_val, bool& out, std::string& err)
{
	out = def_val;
	boost::optional<const pt::ptree&> args = root.get_child_optional ("params.arguments");
	if (!args) {
		return true;
	}
	for (const char* k : keys) {
		boost::optional<const pt::ptree&> v = args->get_child_optional (k);
		if (!v) {
			continue;
		}
		std::string s = v->get_value<std::string> ();
		if (s == "true" || s == "1") {
			out = true;
			return true;
		}
		if (s == "false" || s == "0") {
			out = false;
			return true;
		}
		err = std::string (k) + " must be true or false";
		return false;
	}
	return true;
}

static std::string
hx_macro_one_json (const std::shared_ptr<ARDOUR::Route>& r, const std::shared_ptr<ARDOUR::MacroControl>& mc)
{
	std::ostringstream os;
	os << "{\"index\":" << mc->macro_index ()
	   << ",\"name\":\"" << json_escape (mc->macro_name ()) << "\""
	   << ",\"value\":" << hx_auto_num (mc->get_value (), 6)
	   << ",\"automationControl\":\"macro:" << mc->macro_index () << "\""
	   << ",\"automationState\":\"" << json_escape (ARDOUR::auto_state_to_string (mc->automation_state ())) << "\""
	   << ",\"targets\":[";
	const ARDOUR::MacroControl::TargetList tlist = mc->targets ();
	for (size_t i = 0; i < tlist.size (); ++i) {
		const ARDOUR::MacroControl::Target& t = tlist[i];
		if (i > 0) {
			os << ",";
		}
		int         plugin_index = -1;
		int         param_index  = -1;
		std::string plugin_name;
		std::string param_name;
		double      cur_val = 0.0;
		bool        has_val = false;
		if (std::shared_ptr<ARDOUR::PluginInsert> pi = t.plugin_insert.lock ()) {
			plugin_name = pi->display_name ();
			if (r) {
				for (uint32_t n = 0;; ++n) {
					std::shared_ptr<ARDOUR::Processor> p = r->nth_plugin (n);
					if (!p) {
						break;
					}
					if (p->id () == pi->id ()) {
						plugin_index = (int)n;
						break;
					}
				}
			}
			if (std::shared_ptr<ARDOUR::Plugin> pip = pi->plugin ()) {
				for (uint32_t ppi = 0; ppi < pip->parameter_count (); ++ppi) {
					bool           ok  = false;
					const uint32_t cid = pip->nth_parameter (ppi, ok);
					if (ok && cid == t.control_id) {
						param_index = (int)ppi;
						break;
					}
				}
				param_name = pip->describe_parameter (Evoral::Parameter (ARDOUR::PluginAutomation, 0, t.control_id));
			}
		}
		if (std::shared_ptr<ARDOUR::AutomationControl> ctrl = t.control.lock ()) {
			cur_val = ctrl->get_value ();
			has_val = true;
		}
		os << "{\"mappingId\":\"" << json_escape (t.id) << "\""
		   << ",\"processorId\":\"" << json_escape (t.processor_id.to_s ()) << "\""
		   << ",\"pluginIndex\":" << plugin_index
		   << ",\"pluginName\":\"" << json_escape (plugin_name) << "\""
		   << ",\"controlId\":" << t.control_id
		   << ",\"parameterIndex\":" << param_index
		   << ",\"parameterName\":\"" << json_escape (param_name) << "\""
		   << ",\"min\":" << hx_auto_num (t.min_val, 6)
		   << ",\"max\":" << hx_auto_num (t.max_val, 6)
		   << ",\"curve\":\"" << json_escape (ARDOUR::MacroControl::curve_to_string (t.curve)) << "\"";
		if (has_val) {
			os << ",\"currentValue\":" << hx_auto_num (cur_val, 6);
		} else {
			os << ",\"currentValue\":null";
		}
		os << "}";
	}
	os << "]}";
	return os.str ();
}

static std::string
hx_macro_list (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, root, id] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Route> r = hx_macro_route (*sess, root, err);
		if (!r) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::MacroBankProcessor> bank = ARDOUR::MacroBankProcessor::find_on_route (r);
		std::ostringstream                          os;
		os << "{\"trackId\":\"" << json_escape (r->id ().to_s ()) << "\""
		   << ",\"trackName\":\"" << json_escape (r->name ()) << "\""
		   << ",\"hasBank\":" << (bank ? "true" : "false")
		   << ",\"macros\":[";
		for (uint32_t i = 0; i < ARDOUR::MacroBankProcessor::NUM_MACROS; ++i) {
			if (i > 0) {
				os << ",";
			}
			if (bank && bank->macro (i)) {
				os << hx_macro_one_json (r, bank->macro (i));
			} else {
				os << "{\"index\":" << i
				   << ",\"name\":\"Macro " << (i + 1) << "\""
				   << ",\"value\":0.000000"
				   << ",\"automationControl\":\"macro:" << i << "\""
				   << ",\"automationState\":\"Off\""
				   << ",\"targets\":[]}";
			}
		}
		os << "]}";
		return hx_result (id, string_compose ("Macros for track %1", r->name ()), os.str ());
	});
}

static std::string
hx_macro_set (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId", "macro_index", "macroIndex", "value", "name" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::string           err;
	std::optional<int>    macro_idx;
	std::optional<double> value;
	if (!hx_macro_opt_int (root, { "macro_index", "macroIndex" }, 0, (int)ARDOUR::MacroBankProcessor::NUM_MACROS - 1, macro_idx, err) ||
	    !hx_macro_opt_double (root, { "value" }, value, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	if (!macro_idx) {
		return jsonrpc_error (id, -32602, "macro_index is required (0..7)");
	}
	if (value && (*value < 0.0 || *value > 1.0)) {
		return jsonrpc_error (id, -32602, "value must be in 0..1");
	}
	std::optional<std::string> name = hx_arg_string (root, { "name" });
	if (!value && !name) {
		return jsonrpc_error (id, -32602, "Provide at least one of value or name");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, root, id, macro_idx, value, name] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Route> r = hx_macro_route (*sess, root, err);
		if (!r) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::MacroBankProcessor> bank = ARDOUR::MacroBankProcessor::ensure_on_route (*sess, r);
		if (!bank) {
			return jsonrpc_error (id, -32603, "Failed to attach macro bank to track");
		}
		std::shared_ptr<ARDOUR::MacroControl> mc = bank->macro ((uint32_t)*macro_idx);
		if (!mc) {
			return jsonrpc_error (id, -32602, "Invalid macro_index");
		}

		std::unique_ptr<XMLNode> before (bank->snapshot_state ());
		if (name) {
			mc->set_macro_name (*name);
		}
		if (value) {
			mc->set_value (*value, PBD::Controllable::NoGroup);
		}
		std::unique_ptr<XMLNode> after (bank->snapshot_state ());

		sess->begin_reversible_command ("set macro");
		sess->add_command (new ARDOUR::MacroBankCommand (bank, "set macro", *before, *after));
		sess->commit_reversible_command ();

		std::string st = hx_macro_one_json (r, mc);
		st.insert (st.size () - 1, ",\"undoable\":true");
		return hx_result (id, string_compose ("Updated macro %1 on %2", *macro_idx, r->name ()), st);
	});
}

static std::string
hx_macro_map (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root,
	                      { "track_id", "trackId", "macro_index", "macroIndex", "plugin_index", "pluginIndex", "parameter_index", "parameterIndex", "control_id", "controlId", "min", "max", "curve", "replace" },
	                      bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::string           err;
	std::optional<int>    macro_idx, plugin_idx, param_idx, control_id;
	std::optional<double> min_opt, max_opt;
	bool                  replace = false;
	if (!hx_macro_opt_int (root, { "macro_index", "macroIndex" }, 0, (int)ARDOUR::MacroBankProcessor::NUM_MACROS - 1, macro_idx, err) ||
	    !hx_macro_opt_int (root, { "plugin_index", "pluginIndex" }, 0, 1024, plugin_idx, err) ||
	    !hx_macro_opt_int (root, { "parameter_index", "parameterIndex" }, 0, 65535, param_idx, err) ||
	    !hx_macro_opt_int (root, { "control_id", "controlId" }, 0, 65535, control_id, err) ||
	    !hx_macro_opt_double (root, { "min" }, min_opt, err) ||
	    !hx_macro_opt_double (root, { "max" }, max_opt, err) ||
	    !hx_macro_opt_bool (root, { "replace" }, false, replace, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	if (!macro_idx) {
		return jsonrpc_error (id, -32602, "macro_index is required (0..7)");
	}
	if (!plugin_idx) {
		return jsonrpc_error (id, -32602, "plugin_index is required");
	}
	if (!param_idx && !control_id) {
		return jsonrpc_error (id, -32602, "Provide parameter_index or control_id");
	}
	ARDOUR::MacroControl::CurveType curve = ARDOUR::MacroControl::Linear;
	if (std::optional<std::string> cs = hx_arg_string (root, { "curve" })) {
		if (!ARDOUR::MacroControl::string_to_curve (*cs, curve)) {
			return jsonrpc_error (id, -32602, "curve must be linear, log or exp");
		}
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, root, id, macro_idx, plugin_idx, param_idx, control_id, min_opt, max_opt, curve, replace] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Route> r = hx_macro_route (*sess, root, err);
		if (!r) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::Processor> proc = r->nth_plugin ((uint32_t)*plugin_idx);
		if (!proc) {
			return jsonrpc_error (id, -32602, string_compose ("No plug-in at index %1 on track %2", *plugin_idx, r->name ()));
		}
		std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
		if (!pi || !pi->plugin ()) {
			return jsonrpc_error (id, -32602, "Processor is not a plug-in");
		}
		std::shared_ptr<ARDOUR::Plugin> pip = pi->plugin ();

		uint32_t cid = 0;
		if (control_id) {
			cid = (uint32_t)*control_id;
		} else {
			bool ok = false;
			cid     = pip->nth_parameter ((uint32_t)*param_idx, ok);
			if (!ok) {
				return jsonrpc_error (id, -32602, string_compose ("No parameter at index %1", *param_idx));
			}
		}
		if (!pip->parameter_is_input (cid) || !pip->parameter_is_control (cid)) {
			return jsonrpc_error (id, -32602, "Target parameter is not a writable input control");
		}
		const Evoral::Parameter                    param (ARDOUR::PluginAutomation, 0, cid);
		std::shared_ptr<ARDOUR::AutomationControl> ctrl = pi->automation_control (param);
		if (!ctrl) {
			return jsonrpc_error (id, -32602, "Target parameter has no automation control");
		}

		std::shared_ptr<ARDOUR::MacroBankProcessor> bank = ARDOUR::MacroBankProcessor::ensure_on_route (*sess, r);
		if (!bank) {
			return jsonrpc_error (id, -32603, "Failed to attach macro bank to track");
		}
		std::shared_ptr<ARDOUR::MacroControl> mc = bank->macro ((uint32_t)*macro_idx);
		if (!mc) {
			return jsonrpc_error (id, -32602, "Invalid macro_index");
		}

		ARDOUR::MacroControl::Target t;
		t.processor_id  = pi->id ();
		t.control_id    = cid;
		t.min_val       = min_opt ? *min_opt : (double)ctrl->lower ();
		t.max_val       = max_opt ? *max_opt : (double)ctrl->upper ();
		t.curve         = curve;
		t.plugin_insert = pi;
		t.control       = ctrl;
#ifdef LV2_SUPPORT
		if (std::shared_ptr<ARDOUR::LV2Plugin> lv2 = std::dynamic_pointer_cast<ARDOUR::LV2Plugin> (pip)) {
			t.lv2_symbol = lv2->port_symbol (cid);
		}
#endif
		const ARDOUR::AutoState prev_state = ctrl->automation_state ();
		const double            prev_value = ctrl->get_value ();

		std::unique_ptr<XMLNode> before (bank->snapshot_state ());
		const std::string        mapping_id = mc->add_target (t, replace);
		std::unique_ptr<XMLNode> after (bank->snapshot_state ());

		/* undo also puts back the value (and automation state) the new mapping overwrote */
		ARDOUR::MacroBankCommand* cmd = new ARDOUR::MacroBankCommand (bank, "map macro", *before, *after);
		cmd->add_undo_value (ctrl, prev_value, prev_state);
		sess->begin_reversible_command ("map macro");
		sess->add_command (cmd);
		sess->commit_reversible_command ();

		std::ostringstream os;
		os << "{\"mappingId\":\"" << json_escape (mapping_id) << "\""
		   << ",\"macroIndex\":" << *macro_idx
		   << ",\"processorId\":\"" << json_escape (pi->id ().to_s ()) << "\""
		   << ",\"controlId\":" << cid
		   << ",\"min\":" << hx_auto_num (t.min_val, 6)
		   << ",\"max\":" << hx_auto_num (t.max_val, 6)
		   << ",\"curve\":\"" << json_escape (ARDOUR::MacroControl::curve_to_string (t.curve)) << "\""
		   << ",\"currentValue\":" << hx_auto_num (ctrl->get_value (), 6)
		   << ",\"replacedAutomationState\":\"" << json_escape (ARDOUR::auto_state_to_string (prev_state)) << "\""
		   << ",\"undoable\":true}";
		return hx_result (id, string_compose ("Mapped macro %1 to %2", *macro_idx, pip->describe_parameter (param)), os.str ());
	});
}

static std::string
hx_macro_unmap (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId", "macro_index", "macroIndex", "mapping_id", "mappingId" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::string        err;
	std::optional<int> macro_idx;
	if (!hx_macro_opt_int (root, { "macro_index", "macroIndex" }, 0, (int)ARDOUR::MacroBankProcessor::NUM_MACROS - 1, macro_idx, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	if (!macro_idx) {
		return jsonrpc_error (id, -32602, "macro_index is required (0..7)");
	}
	std::optional<std::string> mapping_id = hx_arg_string (root, { "mapping_id", "mappingId" });
	if (!mapping_id || mapping_id->empty ()) {
		return jsonrpc_error (id, -32602, "mapping_id is required");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, root, id, macro_idx, mapping_id] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Route> r = hx_macro_route (*sess, root, err);
		if (!r) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::MacroBankProcessor> bank = ARDOUR::MacroBankProcessor::find_on_route (r);
		if (!bank) {
			return jsonrpc_error (id, -32602, "Track has no macro bank");
		}
		std::shared_ptr<ARDOUR::MacroControl> mc = bank->macro ((uint32_t)*macro_idx);
		if (!mc) {
			return jsonrpc_error (id, -32602, "Invalid macro_index");
		}

		std::unique_ptr<XMLNode> before (bank->snapshot_state ());
		if (!mc->remove_target (*mapping_id)) {
			return jsonrpc_error (id, -32602, "Mapping not found: " + *mapping_id);
		}
		std::unique_ptr<XMLNode> after (bank->snapshot_state ());

		sess->begin_reversible_command ("unmap macro");
		sess->add_command (new ARDOUR::MacroBankCommand (bank, "unmap macro", *before, *after));
		sess->commit_reversible_command ();

		std::ostringstream os;
		os << "{\"removed\":true,\"mappingId\":\"" << json_escape (*mapping_id) << "\",\"macroIndex\":" << *macro_idx << ",\"undoable\":true}";
		return hx_result (id, string_compose ("Removed macro mapping %1", *mapping_id), os.str ());
	});
}

static bool
dispatch_hx_macro_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "macro/list") {
		response = hx_guarded (id, [&] () { return hx_macro_list (session, loop, root, id); });
	} else if (tool_name == "macro/set") {
		response = hx_guarded (id, [&] () { return hx_macro_set (session, loop, root, id); });
	} else if (tool_name == "macro/map") {
		response = hx_guarded (id, [&] () { return hx_macro_map (session, loop, root, id); });
	} else if (tool_name == "macro/unmap") {
		response = hx_guarded (id, [&] () { return hx_macro_unmap (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}


static std::string
hx_lat_engine_get (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, {}, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, id] () -> std::string {
		ARDOUR::AudioEngine*                 ae      = ARDOUR::AudioEngine::instance ();
		std::shared_ptr<ARDOUR::AudioBackend> backend = ae ? ae->current_backend () : std::shared_ptr<ARDOUR::AudioBackend> ();

		const uint32_t    sr             = sess->nominal_sample_rate ();
		const uint32_t    buf_size       = ae ? ae->samples_per_cycle () : 0;
		const std::string backend_name   = ae ? ae->current_backend_name () : "";
		const uint32_t    sys_in         = backend ? backend->systemic_input_latency () : 0;
		const uint32_t    sys_out        = backend ? backend->systemic_output_latency () : 0;
		const samplecnt_t worst_playback = sess->worst_output_latency ();
		const samplecnt_t worst_capture  = sess->worst_input_latency ();
		const samplecnt_t worst_route    = sess->worst_route_latency ();
		const samplecnt_t io_lat         = sess->io_latency ();

		std::ostringstream ss;
		ss << "{\"sample_rate\":" << sr
		   << ",\"buffer_size\":" << buf_size
		   << ",\"buffer_size_ms\":" << hx_lat_samples_to_ms (buf_size, sr)
		   << ",\"backend\":\"" << json_escape (backend_name) << "\""
		   << ",\"system_input_latency_samples\":" << sys_in
		   << ",\"system_input_latency_ms\":" << hx_lat_samples_to_ms (sys_in, sr)
		   << ",\"system_output_latency_samples\":" << sys_out
		   << ",\"system_output_latency_ms\":" << hx_lat_samples_to_ms (sys_out, sr)
		   << ",\"worst_playback_latency_samples\":" << worst_playback
		   << ",\"worst_playback_latency_ms\":" << hx_lat_samples_to_ms ((double)worst_playback, sr)
		   << ",\"worst_capture_latency_samples\":" << worst_capture
		   << ",\"worst_capture_latency_ms\":" << hx_lat_samples_to_ms ((double)worst_capture, sr)
		   << ",\"worst_route_latency_samples\":" << worst_route
		   << ",\"worst_route_latency_ms\":" << hx_lat_samples_to_ms ((double)worst_route, sr)
		   << ",\"io_latency_samples\":" << io_lat
		   << ",\"io_latency_ms\":" << hx_lat_samples_to_ms ((double)io_lat, sr)
		   << "}";
		return hx_result (id, "Engine latency and buffer info", ss.str ());
	});
}

static std::string
hx_lat_track_get (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string rid = hx_arg_string (root, { "track_id" }).value_or ("");
	if (rid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, rid, id] () -> std::string {
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, rid);
		if (!r) {
			return jsonrpc_error (id, -32602, "Track not found (track_id must be a route id from tracks_list)");
		}

		const uint32_t    sr             = sess->nominal_sample_rate ();
		const samplecnt_t route_lat      = r->signal_latency ();
		const samplecnt_t playback_lat   = r->playback_latency (false);
		const samplecnt_t playback_total = r->playback_latency (true);
		/* alignment: the latency-compensation delay this route adds (its DelayLine) to line up with the others */
		samplecnt_t align_offset = 0;
		r->foreach_processor ([&] (std::weak_ptr<ARDOUR::Processor> wp) {
			if (std::shared_ptr<ARDOUR::DelayLine> dl = std::dynamic_pointer_cast<ARDOUR::DelayLine> (wp.lock ())) {
				align_offset += dl->delay ();
			}
		});

		std::ostringstream ss;
		ss << "{\"track_id\":\"" << json_escape (r->id ().to_s ()) << "\""
		   << ",\"name\":\"" << json_escape (r->name ()) << "\""
		   << ",\"sample_rate\":" << sr
		   << ",\"route_latency_samples\":" << route_lat
		   << ",\"route_latency_ms\":" << hx_lat_samples_to_ms ((double)route_lat, sr)
		   << ",\"playback_latency_samples\":" << playback_lat
		   << ",\"playback_latency_ms\":" << hx_lat_samples_to_ms ((double)playback_lat, sr)
		   << ",\"playback_latency_incl_downstream_samples\":" << playback_total
		   << ",\"playback_latency_incl_downstream_ms\":" << hx_lat_samples_to_ms ((double)playback_total, sr)
		   << ",\"alignment_offset_samples\":" << align_offset
		   << ",\"alignment_offset_ms\":" << hx_lat_samples_to_ms ((double)align_offset, sr)
		   << ",\"processors\":[";

		bool first = true;
		r->foreach_processor ([&] (std::weak_ptr<ARDOUR::Processor> wp) {
			std::shared_ptr<ARDOUR::Processor> p = wp.lock ();
			if (!p) {
				return;
			}
			const bool        is_plugin = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (p) != nullptr;
			const samplecnt_t plat      = p->signal_latency ();
			if (!first) {
				ss << ",";
			}
			first = false;
			ss << "{\"id\":\"" << json_escape (p->id ().to_s ()) << "\""
			   << ",\"name\":\"" << json_escape (p->display_name ()) << "\""
			   << ",\"active\":" << (p->active () ? "true" : "false")
			   << ",\"is_plugin\":" << (is_plugin ? "true" : "false")
			   << ",\"latency_samples\":" << plat
			   << ",\"latency_ms\":" << hx_lat_samples_to_ms ((double)plat, sr)
			   << "}";
		});

		ss << "]}";
		return hx_result (id, "Track latency info", ss.str ());
	});
}

static bool
dispatch_hx_latency_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "engine/get_latency" || tool_name == "engine_get_latency" || tool_name == "engine.get_latency") {
		response = hx_guarded (id, [&] () { return hx_lat_engine_get (session, loop, root, id); });
	} else if (tool_name == "track/get_latency" || tool_name == "track_get_latency" || tool_name == "track.get_latency") {
		response = hx_guarded (id, [&] () { return hx_lat_track_get (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix latency ---- */

/* ------------------------------------------------------------------------
 * Hypnomix scenes: scene_list and scene_rename.
 * Own block and dispatcher (dispatch_hx_scenes_tool_call).
 *
 * Scene names are stored in Session extra XML ("HypnomixScenes") as
 * <Scene index="N" name="..."/> so save/reopen keeps them. When a scene has
 * no custom name, scene_list returns "Scene <N+1>" (matching the Session
 * view's default label). scene_rename records one undo step via
 * HxSceneRenameCommand. Per-scene tempo/meter is intentionally omitted:
 * TriggerBox and Session::trigger_cue_row have no per-scene tempo or meter
 * and launching a scene never changes the session tempo map.
 * ------------------------------------------------------------------------ */

static const char* HX_SCENES_XML = "HypnomixScenes";

static std::string
hx_scene_trim (const std::string& s)
{
	const size_t first = s.find_first_not_of (" \t\r\n");
	if (first == std::string::npos) {
		return std::string ();
	}
	const size_t last = s.find_last_not_of (" \t\r\n");
	return s.substr (first, last - first + 1);
}

static std::string
hx_scene_default_name (int32_t index)
{
	return string_compose ("Scene %1", index + 1);
}

static std::string
hx_scene_custom_name (ARDOUR::Session& session, int32_t index)
{
	XMLNode* root = session.extra_xml (HX_SCENES_XML);
	if (!root) {
		return std::string ();
	}
	for (auto const* child : root->children ("Scene")) {
		int32_t idx = -1;
		if (child->get_property ("index", idx) && idx == index) {
			std::string nm;
			if (child->get_property ("name", nm)) {
				return nm;
			}
		}
	}
	return std::string ();
}

static void
hx_scene_set_custom_name (ARDOUR::Session& session, int32_t index, const std::string& name)
{
	XMLNode* old = session.extra_xml (HX_SCENES_XML);
	XMLNode* n   = new XMLNode (HX_SCENES_XML);
	if (old) {
		for (auto const* child : old->children ("Scene")) {
			int32_t idx = -1;
			if (child->get_property ("index", idx) && idx == index) {
				continue;
			}
			n->add_child_copy (*child);
		}
	}
	if (!name.empty ()) {
		XMLNode* c = n->add_child ("Scene");
		c->set_property ("index", index);
		c->set_property ("name", name);
	}
	session.add_extra_xml (*n);
	session.set_dirty ();
}

class HxSceneRenameCommand : public PBD::Command
{
public:
	HxSceneRenameCommand (ARDOUR::Session& session, int32_t index, std::string before, std::string after)
		: PBD::Command ("rename scene")
		, _session (session)
		, _index (index)
		, _before (std::move (before))
		, _after (std::move (after))
	{
	}

	~HxSceneRenameCommand ()
	{
		drop_references ();
	}

	void operator() ()
	{
		hx_scene_set_custom_name (_session, _index, _after);
	}

	void undo ()
	{
		hx_scene_set_custom_name (_session, _index, _before);
	}

private:
	ARDOUR::Session& _session;
	int32_t          _index;
	std::string      _before;
	std::string      _after;
};

static std::string
hx_scene_list (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& /*root*/, const std::string& id)
{
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, id] () -> std::string {
		const int32_t count = ARDOUR::TriggerBox::default_triggers_per_box;
		const double  sr    = (double) sess->sample_rate ();

		struct CuePos {
			std::string id;
			samplepos_t samples;
		};
		std::map<int32_t, std::vector<CuePos> > cue_markers;
		if (sess->locations ()) {
			for (auto const* loc : sess->locations ()->list ()) {
				if (loc && loc->is_cue_marker ()) {
					const int32_t cid = loc->cue_id ();
					if (cid >= 0 && cid < count) {
						cue_markers[cid].push_back ({ loc->id ().to_s (), loc->start ().samples () });
					}
				}
			}
		}

		std::ostringstream ss;
		ss << "{\"count\":" << count << ",\"scenes\":[";
		for (int32_t i = 0; i < count; ++i) {
			const std::string custom  = hx_scene_custom_name (*sess, i);
			const std::string display = custom.empty () ? hx_scene_default_name (i) : custom;
			ss << (i ? "," : "") << "{\"index\":" << i
			   << ",\"name\":\"" << json_escape (display) << "\""
			   << ",\"customName\":" << (custom.empty () ? std::string ("null") : (std::string ("\"") + json_escape (custom) + "\""));

			auto it = cue_markers.find (i);
			if (it != cue_markers.end () && !it->second.empty ()) {
				const samplepos_t first_samples = it->second.front ().samples;
				ss << ",\"cueMarkerSamples\":" << first_samples
				   << ",\"cueMarkerSeconds\":" << (sr > 0.0 ? ((double) first_samples / sr) : 0.0)
				   << ",\"cueMarkers\":[";
				for (size_t k = 0; k < it->second.size (); ++k) {
					const CuePos& cp = it->second[k];
					ss << (k ? "," : "") << "{\"id\":\"" << json_escape (cp.id) << "\""
					   << ",\"samples\":" << cp.samples
					   << ",\"seconds\":" << (sr > 0.0 ? ((double) cp.samples / sr) : 0.0) << "}";
				}
				ss << "]";
			} else {
				ss << ",\"cueMarkerSamples\":null,\"cueMarkerSeconds\":null,\"cueMarkers\":[]";
			}
			ss << "}";
		}
		ss << "]}";
		return hx_result (id, string_compose ("%1 scenes", count), ss.str ());
	});
}

static std::string
hx_scene_rename (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::optional<double> v;
	if (!hx_arg_number (root, { "index", "scene", "row" }, v) || !v || *v < 0 || *v != std::floor (*v) || *v >= ARDOUR::TriggerBox::default_triggers_per_box) {
		return jsonrpc_error (id, -32602, string_compose ("index must be an integer from 0 to %1", ARDOUR::TriggerBox::default_triggers_per_box - 1));
	}
	std::optional<std::string> raw_name = hx_arg_string (root, { "name" });
	if (!raw_name) {
		return jsonrpc_error (id, -32602, "Missing name");
	}
	const std::string name = hx_scene_trim (*raw_name);
	if (name.empty ()) {
		return jsonrpc_error (id, -32602, "name must not be empty");
	}
	const int32_t    scene = (int32_t) *v;
	ARDOUR::Session* sess  = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, scene, name, id] () -> std::string {
		const std::string before_custom  = hx_scene_custom_name (*sess, scene);
		const std::string before_display = before_custom.empty () ? hx_scene_default_name (scene) : before_custom;
		const bool        changed        = (before_custom != name);
		if (changed) {
			sess->begin_reversible_command ("rename scene");
			hx_scene_set_custom_name (*sess, scene, name);
			sess->add_command (new HxSceneRenameCommand (*sess, scene, before_custom, name));
			sess->commit_reversible_command ();
		}
		std::ostringstream ss;
		ss << "{\"index\":" << scene
		   << ",\"name\":\"" << json_escape (name) << "\""
		   << ",\"previousName\":\"" << json_escape (before_display) << "\""
		   << ",\"changed\":" << (changed ? "true" : "false")
		   << ",\"undoable\":true}";
		return hx_result (id, string_compose ("Scene %1 renamed to \"%2\"", scene + 1, name), ss.str ());
	});
}

static bool
dispatch_hx_scenes_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "scene/list") {
		response = hx_guarded (id, [&] () { return hx_scene_list (session, loop, root, id); });
	} else if (tool_name == "scene/rename") {
		response = hx_guarded (id, [&] () { return hx_scene_rename (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix scenes ---- */

/* ==== Hypnomix solo: track_set_solo_isolate, track_set_solo_safe, track_set_listen,
 * session_set_solo_mode, session_clear_solos, session_set_monitor_section ==== */

static const char*
hx_solo_mode_name ()
{
	if (!ARDOUR::Config->get_solo_control_is_listen_control ()) {
		return "in_place";
	}
	return (ARDOUR::Config->get_listen_position () == ARDOUR::PreFaderListen) ? "pre_fader" : "after_fader";
}

static bool
hx_solo_req_bool (const pt::ptree& root, const char* key, bool& out, std::string& err)
{
	std::optional<bool> v = get_optional_std<bool> (root, std::string ("params.arguments.") + key);
	if (!v) {
		err = std::string ("Missing boolean ") + key;
		return false;
	}
	out = *v;
	return true;
}

static std::string
hx_track_set_solo_isolate (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string rid = hx_arg_string (root, { "track_id", "id" }).value_or ("");
	if (rid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	bool        on = false;
	std::string err;
	if (!hx_solo_req_bool (root, "on", on, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, rid, on, id] () -> std::string {
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, rid);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track not found (track_id must be a route id from tracks_list)");
		}
		if (route->is_master () || route->is_monitor () || !route->solo_isolate_control ()) {
			return jsonrpc_error (id, -32602, "Solo isolate is not supported for this route");
		}
		route->solo_isolate_control ()->set_value (on ? 1.0 : 0.0, PBD::Controllable::UseGroup);
		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (route->id ().to_s ()) << "\""
		   << ",\"name\":\"" << json_escape (route->name ()) << "\""
		   << ",\"soloIsolate\":" << (on ? "true" : "false")
		   << "}";
		return hx_result (id, on ? "Solo isolate enabled" : "Solo isolate disabled", ss.str ());
	});
}

static std::string
hx_track_set_solo_safe (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string rid = hx_arg_string (root, { "track_id", "id" }).value_or ("");
	if (rid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	bool        on = false;
	std::string err;
	if (!hx_solo_req_bool (root, "on", on, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, rid, on, id] () -> std::string {
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, rid);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track not found (track_id must be a route id from tracks_list)");
		}
		if (route->is_master () || route->is_monitor () || !route->solo_safe_control ()) {
			return jsonrpc_error (id, -32602, "Solo safe is not supported for this route");
		}
		route->solo_safe_control ()->set_value (on ? 1.0 : 0.0, PBD::Controllable::UseGroup);
		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (route->id ().to_s ()) << "\""
		   << ",\"name\":\"" << json_escape (route->name ()) << "\""
		   << ",\"soloSafe\":" << (route->solo_safe_control ()->solo_safe () ? "true" : "false")
		   << "}";
		return hx_result (id, on ? "Solo safe enabled" : "Solo safe disabled", ss.str ());
	});
}

static std::string
hx_track_set_listen (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string rid = hx_arg_string (root, { "track_id", "id" }).value_or ("");
	if (rid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	bool        on = false;
	std::string err;
	if (!hx_solo_req_bool (root, "on", on, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, rid, on, id] () -> std::string {
		if (!sess->monitor_out ()) {
			return jsonrpc_error (id, -32602, "This session has no monitor section; call session_set_monitor_section with on=true to turn it on.");
		}
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, rid);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track not found (track_id must be a route id from tracks_list)");
		}
		if (route->is_master () || route->is_monitor ()) {
			return jsonrpc_error (id, -32602, "Listen is not supported for this route");
		}
		if (!route->monitor_send () || !route->solo_control ()) {
			return jsonrpc_error (id, -32602, "This route has no monitor send");
		}
		if (!ARDOUR::Config->get_solo_control_is_listen_control ()) {
			return jsonrpc_error (id, -32602, "Listen needs solo mode after_fader or pre_fader; call session_set_solo_mode first.");
		}
		/* In listen mode the solo control is the listen control (as on the mixer strip): going through it
		 * activates the monitor send and makes the session count the listener, so the monitor bus drops
		 * the master mix and carries only the listened routes. Activating the send directly would not. */
		sess->set_control (route->solo_control (), on ? 1.0 : 0.0, PBD::Controllable::NoGroup);
		const char* pos = (ARDOUR::Config->get_listen_position () == ARDOUR::PreFaderListen) ? "pre_fader" : "after_fader";
		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (route->id ().to_s ()) << "\""
		   << ",\"name\":\"" << json_escape (route->name ()) << "\""
		   << ",\"listen\":" << (on ? "true" : "false")
		   << ",\"listenPosition\":\"" << pos << "\""
		   << "}";
		return hx_result (id, on ? "Listen enabled" : "Listen disabled", ss.str ());
	});
}

static std::string
hx_session_set_solo_mode (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string mode = hx_arg_string (root, { "mode" }).value_or ("");
	if (mode != "in_place" && mode != "after_fader" && mode != "pre_fader") {
		return jsonrpc_error (id, -32602, "mode must be in_place, after_fader, or pre_fader");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, mode, id] () -> std::string {
		if (mode == "in_place") {
			ARDOUR::Config->set_solo_control_is_listen_control (false);
		} else {
			if (!sess->monitor_out ()) {
				return jsonrpc_error (id, -32602, "Solo listen mode needs a monitor section; call session_set_monitor_section with on=true to turn it on.");
			}
			ARDOUR::Config->set_listen_position (mode == "pre_fader" ? ARDOUR::PreFaderListen : ARDOUR::AfterFaderListen);
			ARDOUR::Config->set_solo_control_is_listen_control (true);
		}
		std::ostringstream ss;
		ss << "{\"mode\":\"" << hx_solo_mode_name () << "\""
		   << ",\"monitorSection\":" << (sess->monitor_out () ? "true" : "false")
		   << "}";
		return hx_result (id, std::string ("Solo mode set to ") + hx_solo_mode_name (), ss.str ());
	});
}

static std::string
hx_session_clear_solos (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& id)
{
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, id] () -> std::string {
		sess->cancel_all_solo ();
		std::shared_ptr<ARDOUR::RouteList const> routes = sess->get_routes ();
		if (routes) {
			for (auto const& r : *routes) {
				if (r && r->monitor_send () && r->monitor_send ()->active ()) {
					r->monitor_send ()->deactivate ();
				}
			}
		}
		std::ostringstream ss;
		ss << "{\"cleared\":true"
		   << ",\"soloing\":" << (sess->soloing () ? "true" : "false")
		   << ",\"listening\":" << (sess->listening () ? "true" : "false")
		   << "}";
		return hx_result (id, "All solos cleared", ss.str ());
	});
}

static std::string
hx_session_set_monitor_section (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	bool        on = false;
	std::string err;
	if (!hx_solo_req_bool (root, "on", on, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, on, id] () -> std::string {
		if (on && !sess->monitor_out ()) {
			if (ARDOUR::Config->get_use_monitor_bus ()) {
				ARDOUR::Config->set_use_monitor_bus (false);
			}
			ARDOUR::Config->set_use_monitor_bus (true);
		} else if (!on && sess->monitor_out ()) {
			if (!ARDOUR::Config->get_use_monitor_bus ()) {
				ARDOUR::Config->set_use_monitor_bus (true);
			}
			ARDOUR::Config->set_use_monitor_bus (false);
		}
		const bool has_mon = (sess->monitor_out () != nullptr);
		std::ostringstream ss;
		ss << "{\"monitorSection\":" << (has_mon ? "true" : "false")
		   << ",\"soloMode\":\"" << hx_solo_mode_name () << "\""
		   << "}";
		return hx_result (id, has_mon ? "Monitor section enabled" : "Monitor section disabled", ss.str ());
	});
}

static bool
dispatch_hx_solo_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "track/set_solo_isolate") {
		response = hx_guarded (id, [&] () { return hx_track_set_solo_isolate (session, loop, root, id); });
	} else if (tool_name == "track/set_solo_safe") {
		response = hx_guarded (id, [&] () { return hx_track_set_solo_safe (session, loop, root, id); });
	} else if (tool_name == "track/set_listen") {
		response = hx_guarded (id, [&] () { return hx_track_set_listen (session, loop, root, id); });
	} else if (tool_name == "session/set_solo_mode") {
		response = hx_guarded (id, [&] () { return hx_session_set_solo_mode (session, loop, root, id); });
	} else if (tool_name == "session/clear_solos") {
		response = hx_guarded (id, [&] () { return hx_session_clear_solos (session, loop, id); });
	} else if (tool_name == "session/set_monitor_section") {
		response = hx_guarded (id, [&] () { return hx_session_set_monitor_section (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix solo ---- */

/* ==== Hypnomix VCA: vca_list, vca_create, vca_remove, vca_assign, vca_unassign, vca_set_gain_db, vca_set_mute,
 * vca_set_solo. One block with its own dispatcher (dispatch_hx_vca_tool_call). Uses VCAManager and Slavable::assign /
 * Slavable::unassign as the mixer's VCA strip does. VCAManager::create_vca and remove_vca are not undo steps in the
 * engine; each reports undoable: false. ==== */

static std::shared_ptr<ARDOUR::VCA>
hxv_find_vca (ARDOUR::Session& s, const std::string& vca_id)
{
	if (vca_id.empty ()) {
		return std::shared_ptr<ARDOUR::VCA> ();
	}
	const ARDOUR::VCAList vcas = s.vca_manager ().vcas ();
	for (auto const& v : vcas) {
		if (v && v->id ().to_s () == vca_id) {
			return v;
		}
	}
	for (auto const& v : vcas) {
		if (v && v->name () == vca_id) {
			return v;
		}
	}
	return std::shared_ptr<ARDOUR::VCA> ();
}

static std::vector<std::string>
hxv_assigned_track_ids (ARDOUR::Session& s, const std::shared_ptr<ARDOUR::VCA>& vca)
{
	std::vector<std::string> out;
	if (!vca) {
		return out;
	}
	ARDOUR::VCAManager*                      vm     = s.vca_manager_ptr ();
	std::shared_ptr<ARDOUR::RouteList const> routes = s.get_routes ();
	if (!vm || !routes) {
		return out;
	}
	for (auto const& r : *routes) {
		if (!r || r->is_monitor () || r->is_auditioner ()) {
			continue;
		}
		const std::vector<std::shared_ptr<ARDOUR::VCA>> masters = r->masters (vm);
		for (auto const& m : masters) {
			if (m == vca) {
				out.push_back (r->id ().to_s ());
				break;
			}
		}
	}
	return out;
}

static std::string
hxv_vca_json (ARDOUR::Session& s, const std::shared_ptr<ARDOUR::VCA>& vca, std::optional<bool> mute_override = std::nullopt, std::optional<bool> solo_override = std::nullopt)
{
	std::ostringstream ss;
	ss << "{\"id\":\"" << json_escape (vca->id ().to_s ()) << "\""
	   << ",\"number\":" << vca->number ()
	   << ",\"name\":\"" << json_escape (vca->name ()) << "\"";

	double gain = vca->gain_control () ? vca->gain_control ()->get_value () : 1.0;
	if (gain <= 0.0) {
		ss << ",\"gainDb\":null";
	} else {
		ss << ",\"gainDb\":" << std::fixed << std::setprecision (3) << accurate_coefficient_to_dB (gain);
	}

	const bool muted  = mute_override ? *mute_override : (vca->mute_control () && vca->mute_control ()->muted ());
	const bool soloed = solo_override ? *solo_override : (vca->solo_control () && vca->solo_control ()->soloed ());
	ss << ",\"mute\":" << (muted ? "true" : "false")
	   << ",\"solo\":" << (soloed ? "true" : "false")
	   << ",\"assignedTrackIds\":[";

	const std::vector<std::string> assigned = hxv_assigned_track_ids (s, vca);
	for (size_t i = 0; i < assigned.size (); ++i) {
		if (i > 0) {
			ss << ",";
		}
		ss << "\"" << json_escape (assigned[i]) << "\"";
	}
	ss << "]}";
	return ss.str ();
}

static std::string
hxv_vca_list (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& id)
{
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, id] () -> std::string {
		std::ostringstream st;
		st << "{\"vcas\":[";
		bool first = true;
		for (auto const& v : sess->vca_manager ().vcas ()) {
			if (!v) {
				continue;
			}
			st << (first ? "" : ",") << hxv_vca_json (*sess, v);
			first = false;
		}
		st << "]}";
		return hx_result (id, "VCAs", st.str ());
	});
}

static std::string
hxv_vca_create (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string name = hx_arg_string (root, { "name" }).value_or ("");
	ARDOUR::Session*  sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, name, id] () -> std::string {
		const std::string     tmpl = name.empty () ? ARDOUR::VCA::default_name_template () : name;
		const ARDOUR::VCAList vcal = sess->vca_manager ().create_vca (1, tmpl);
		if (vcal.empty () || !vcal.front ()) {
			return jsonrpc_error (id, -32000, "Could not create VCA");
		}
		std::shared_ptr<ARDOUR::VCA> vca = vcal.front ();
		std::string                  st  = hxv_vca_json (*sess, vca);
		st.insert (st.size () - 1, ",\"undoable\":false");
		return hx_result (id, string_compose ("Created VCA '%1'", vca->name ()), st);
	});
}

static std::string
hxv_vca_remove (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string   vca_id = hx_arg_string (root, { "vca_id", "vcaId", "id" }).value_or ("");
	std::optional<bool> confirm;
	if (vca_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing vca_id");
	}
	if (!hxg_arg_tribool (root, { "confirm" }, confirm) || !confirm || !*confirm) {
		return jsonrpc_error (id, -32602, "Removing a VCA requires confirm: true");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, vca_id, id] () -> std::string {
		std::shared_ptr<ARDOUR::VCA> vca = hxv_find_vca (*sess, vca_id);
		if (!vca) {
			return jsonrpc_error (id, -32602, string_compose ("VCA not found: %1", vca_id));
		}
		const std::string removed_id   = vca->id ().to_s ();
		const std::string removed_name = vca->name ();
		sess->vca_manager ().remove_vca (vca);
		std::ostringstream st;
		st << "{\"removed\":true,\"id\":\"" << json_escape (removed_id)
		   << "\",\"name\":\"" << json_escape (removed_name) << "\",\"undoable\":false}";
		return hx_result (id, string_compose ("Removed VCA '%1'", removed_name), st.str ());
	});
}

static std::string
hxv_vca_assign (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id, bool assign)
{
	const std::string              vca_id = hx_arg_string (root, { "vca_id", "vcaId", "id" }).value_or ("");
	const std::vector<std::string> ids    = hxg_arg_strings (root, { "track_ids", "trackIds" });
	if (vca_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing vca_id");
	}
	if (ids.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_ids");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, vca_id, ids, assign, id] () -> std::string {
		std::shared_ptr<ARDOUR::VCA> vca = hxv_find_vca (*sess, vca_id);
		if (!vca) {
			return jsonrpc_error (id, -32602, string_compose ("VCA not found: %1", vca_id));
		}
		std::vector<std::shared_ptr<ARDOUR::Route>> routes;
		routes.reserve (ids.size ());
		for (auto const& tid : ids) {
			std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, tid);
			if (!r) {
				return jsonrpc_error (id, -32602, string_compose ("Track not found: %1", tid));
			}
			if (r->is_master () || r->is_monitor () || r->is_auditioner ()) {
				return jsonrpc_error (id, -32602, string_compose ("Cannot assign %1 to a VCA", r->name ()));
			}
			routes.push_back (r);
		}
		for (auto const& r : routes) {
			if (assign) {
				r->assign (vca);
			} else {
				r->unassign (vca);
			}
		}
		sess->set_dirty ();
		return hx_result (id, string_compose ("%1 %2 track(s) %3 VCA '%4'", assign ? "Assigned" : "Unassigned", routes.size (), assign ? "to" : "from", vca->name ()), hxv_vca_json (*sess, vca));
	});
}

static std::string
hxv_vca_set_gain_db (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string           vca_id = hx_arg_string (root, { "vca_id", "vcaId", "id" }).value_or ("");
	const std::optional<double> db     = get_optional_std<double> (root, "params.arguments.db");
	if (vca_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing vca_id");
	}
	if (!db || !std::isfinite (*db)) {
		return jsonrpc_error (id, -32602, "Missing finite numeric db");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, vca_id, db, id] () -> std::string {
		std::shared_ptr<ARDOUR::VCA> vca = hxv_find_vca (*sess, vca_id);
		if (!vca) {
			return jsonrpc_error (id, -32602, string_compose ("VCA not found: %1", vca_id));
		}
		std::shared_ptr<ARDOUR::GainControl> gc = vca->gain_control ();
		if (!gc) {
			return jsonrpc_error (id, -32000, "VCA has no gain control");
		}
		const ARDOUR::ParameterDescriptor& d = gc->desc ();
		double                             val = 0.0;
		if (*db <= -192.0) {
			val = 0.0;
		} else {
			val = dB_to_coefficient (*db);
			if (val > d.upper * (1.0 + 1e-6)) {
				return jsonrpc_error (id, -32602, string_compose ("%1 dB is above the VCA gain ceiling", *db));
			}
			val = std::min ((double)d.upper, std::max ((double)d.lower, val));
		}
		gc->set_value (val, PBD::Controllable::NoGroup);
		sess->set_dirty ();
		return hx_result (id, string_compose ("Set VCA '%1' gain to %2 dB", vca->name (), *db), hxv_vca_json (*sess, vca));
	});
}

static std::string
hxv_vca_set_mute (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string   vca_id = hx_arg_string (root, { "vca_id", "vcaId", "id" }).value_or ("");
	std::optional<bool> on;
	if (vca_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing vca_id");
	}
	if (!hxg_arg_tribool (root, { "on" }, on) || !on) {
		return jsonrpc_error (id, -32602, "Missing boolean on");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, vca_id, on, id] () -> std::string {
		std::shared_ptr<ARDOUR::VCA> vca = hxv_find_vca (*sess, vca_id);
		if (!vca) {
			return jsonrpc_error (id, -32602, string_compose ("VCA not found: %1", vca_id));
		}
		if (!vca->mute_control ()) {
			return jsonrpc_error (id, -32000, "VCA has no mute control");
		}
		vca->mute_control ()->set_value (*on ? 1.0 : 0.0, PBD::Controllable::NoGroup);
		sess->set_dirty ();
		/* Mute state can lag briefly across threads; echo the requested value on success. */
		return hx_result (id, string_compose ("%1 VCA '%2'", *on ? "Muted" : "Unmuted", vca->name ()), hxv_vca_json (*sess, vca, *on, std::nullopt));
	});
}

static std::string
hxv_vca_set_solo (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string   vca_id = hx_arg_string (root, { "vca_id", "vcaId", "id" }).value_or ("");
	std::optional<bool> on;
	if (vca_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing vca_id");
	}
	if (!hxg_arg_tribool (root, { "on" }, on) || !on) {
		return jsonrpc_error (id, -32602, "Missing boolean on");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, vca_id, on, id] () -> std::string {
		std::shared_ptr<ARDOUR::VCA> vca = hxv_find_vca (*sess, vca_id);
		if (!vca) {
			return jsonrpc_error (id, -32602, string_compose ("VCA not found: %1", vca_id));
		}
		if (!vca->solo_control ()) {
			return jsonrpc_error (id, -32000, "VCA has no solo control");
		}
		vca->solo_control ()->set_value (*on ? 1.0 : 0.0, PBD::Controllable::NoGroup);
		sess->set_dirty ();
		/* Solo state can lag briefly across threads; echo the requested value on success. */
		return hx_result (id, string_compose ("%1 VCA '%2'", *on ? "Soloed" : "Unsoloed", vca->name ()), hxv_vca_json (*sess, vca, std::nullopt, *on));
	});
}

static bool
dispatch_hx_vca_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "vca/list") {
		response = hx_guarded (id, [&] () { return hxv_vca_list (session, loop, id); });
	} else if (tool_name == "vca/create") {
		response = hx_guarded (id, [&] () { return hxv_vca_create (session, loop, root, id); });
	} else if (tool_name == "vca/remove") {
		response = hx_guarded (id, [&] () { return hxv_vca_remove (session, loop, root, id); });
	} else if (tool_name == "vca/assign") {
		response = hx_guarded (id, [&] () { return hxv_vca_assign (session, loop, root, id, true); });
	} else if (tool_name == "vca/unassign") {
		response = hx_guarded (id, [&] () { return hxv_vca_assign (session, loop, root, id, false); });
	} else if (tool_name == "vca/set_gain_db") {
		response = hx_guarded (id, [&] () { return hxv_vca_set_gain_db (session, loop, root, id); });
	} else if (tool_name == "vca/set_mute") {
		response = hx_guarded (id, [&] () { return hxv_vca_set_mute (session, loop, root, id); });
	} else if (tool_name == "vca/set_solo") {
		response = hx_guarded (id, [&] () { return hxv_vca_set_solo (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix VCA ---- */

/* ==== Hypnomix capture: midi_capture_status, midi_capture, midi_capture_clear ====
 * Retroactive MIDI capture from each MIDI track's lock-free input ring (ardour/midi_capture_ring.h).
 * Kept in one block so merges with other Hypnomix tool blocks stay easy. */

static std::string
hxc_capture_status (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string tid = hx_arg_string (root, { "track_id", "trackId" }).value_or ("");
	if (tid.empty () || !is_decimal_pbd_id_string (tid)) {
		return jsonrpc_error (id, -32602, tid.empty () ? "Missing track_id" : "track_id must be a decimal id string (from tracks_list)");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, tid, id] () -> std::string {
		ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
		if (!ae || !ae->running ()) {
			return jsonrpc_error (id, -32000, "The audio engine is not running");
		}
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, tid);
		if (!r) {
			return jsonrpc_error (id, -32602, "track_id is not a track or bus in this session");
		}
		std::shared_ptr<ARDOUR::MidiTrack> mt = std::dynamic_pointer_cast<ARDOUR::MidiTrack> (r);
		if (!mt || !mt->capture_ring ()) {
			return jsonrpc_error (id, -32602, "That track is not a MIDI track");
		}
		std::vector<ARDOUR::MidiCaptureRing::Event> evs;
		mt->capture_ring ()->read_events (evs, ae->sample_time ());
		size_t note_ons = 0;
		for (auto const& e : evs) {
			if (e.size >= 3 && (e.data[0] & 0xf0) == 0x90 && e.data[2] > 0) {
				++note_ons;
			}
		}
		const uint32_t rate = mt->capture_ring ()->sample_rate ();
		const double   span = evs.size () >= 2 ? double (evs.back ().engine_time - evs.front ().engine_time) / double (rate) : 0.0;
		const bool     mon  = (mt->rec_enable_control () && mt->rec_enable_control ()->get_value () != 0) || (mt->monitoring_state () & ARDOUR::MonitoringInput) != 0;

		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (mt->id ().to_s ())
		   << "\",\"name\":\"" << json_escape (mt->name ())
		   << "\",\"events\":" << evs.size ()
		   << ",\"noteOns\":" << note_ons
		   << ",\"spanSeconds\":" << hxm_num (span, 3)
		   << ",\"capturable\":" << (note_ons > 0 ? "true" : "false")
		   << ",\"monitoring\":" << (mon ? "true" : "false")
		   << ",\"maxWindowSeconds\":" << (int)ARDOUR::MidiCaptureRing::MaxWindowSeconds
		   << ",\"capacity\":" << (int)ARDOUR::MidiCaptureRing::RingSize << "}";
		return hx_result (id, string_compose ("%1 MIDI event(s) held (%2 note-ons)", evs.size (), note_ons), ss.str ());
	});
}

static std::string
hxc_capture_clear (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string tid = hx_arg_string (root, { "track_id", "trackId" }).value_or ("");
	if (tid.empty () || !is_decimal_pbd_id_string (tid)) {
		return jsonrpc_error (id, -32602, tid.empty () ? "Missing track_id" : "track_id must be a decimal id string (from tracks_list)");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, tid, id] () -> std::string {
		ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, tid);
		if (!r) {
			return jsonrpc_error (id, -32602, "track_id is not a track or bus in this session");
		}
		std::shared_ptr<ARDOUR::MidiTrack> mt = std::dynamic_pointer_cast<ARDOUR::MidiTrack> (r);
		if (!mt || !mt->capture_ring ()) {
			return jsonrpc_error (id, -32602, "That track is not a MIDI track");
		}
		std::vector<ARDOUR::MidiCaptureRing::Event> evs;
		mt->capture_ring ()->read_events (evs, ae ? ae->sample_time () : -1);
		mt->capture_ring ()->clear ();

		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (mt->id ().to_s ())
		   << "\",\"name\":\"" << json_escape (mt->name ())
		   << "\",\"cleared\":true,\"previousEvents\":" << evs.size () << "}";
		return hx_result (id, string_compose ("Cleared %1 captured MIDI event(s)", evs.size ()), ss.str ());
	});
}

static std::string
hxc_capture (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId", "at", "trim_silence", "trimSilence" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string tid = hx_arg_string (root, { "track_id", "trackId" }).value_or ("");
	if (tid.empty () || !is_decimal_pbd_id_string (tid)) {
		return jsonrpc_error (id, -32602, tid.empty () ? "Missing track_id" : "track_id must be a decimal id string (from tracks_list)");
	}
	const std::string at_arg = hx_arg_string (root, { "at" }).value_or ("");
	if (!at_arg.empty () && at_arg != "playhead" && at_arg != "original_time") {
		return jsonrpc_error (id, -32602, "at must be 'playhead' or 'original_time'");
	}
	std::optional<bool> trim_opt;
	if (!hxm_tristate (root, { "trim_silence", "trimSilence" }, trim_opt)) {
		return jsonrpc_error (id, -32602, "trim_silence must be true or false");
	}
	const bool trim_silence = trim_opt.value_or (true);

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 15000, [sess, tid, at_arg, trim_silence, id] () -> std::string {
		ARDOUR::AudioEngine* ae = ARDOUR::AudioEngine::instance ();
		if (!ae || !ae->running ()) {
			return jsonrpc_error (id, -32000, "The audio engine is not running");
		}
		std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (*sess, tid);
		if (!r) {
			return jsonrpc_error (id, -32602, "track_id is not a track or bus in this session");
		}
		std::shared_ptr<ARDOUR::MidiTrack> mt = std::dynamic_pointer_cast<ARDOUR::MidiTrack> (r);
		if (!mt || !mt->capture_ring ()) {
			return jsonrpc_error (id, -32602, "That track is not a MIDI track");
		}
		std::shared_ptr<ARDOUR::Playlist> playlist = mt->playlist ();
		if (!playlist) {
			return jsonrpc_error (id, -32000, "Track has no active playlist");
		}

		std::vector<ARDOUR::MidiCaptureRing::Event> evs;
		mt->capture_ring ()->read_events (evs, ae->sample_time ());
		if (evs.empty ()) {
			return jsonrpc_error (id, -32000, "No capturable MIDI events in the buffer");
		}

		const uint32_t rate        = mt->capture_ring ()->sample_rate ();
		const int64_t  gap_samples = (int64_t)rate * 2; /* 2 s gap ends a phrase */

		/* Split into phrases separated by >= 2 s of silence and pick the most recent phrase with at least
		 * one note-on. A gap only ends a phrase when no note is held over it, so a long held note or chord
		 * stays in one phrase together with its note-offs. */
		std::vector<bool> boundary (evs.size (), false); /* boundary[i]: a new phrase starts at event i */
		{
			std::vector<int> held (16 * 128, 0);
			int              held_total = 0;
			for (size_t i = 0; i < evs.size (); ++i) {
				if (i > 0 && held_total == 0 && (evs[i].engine_time - evs[i - 1].engine_time) >= gap_samples) {
					boundary[i] = true;
				}
				const auto& e = evs[i];
				if (e.size >= 3) {
					const uint8_t st  = e.data[0] & 0xf0;
					const int     key = (e.data[0] & 0x0f) * 128 + (e.data[1] & 0x7f);
					if (st == 0x90 && e.data[2] > 0) {
						++held[key];
						++held_total;
					} else if ((st == 0x80 || st == 0x90) && held[key] > 0) {
						--held[key];
						--held_total;
					}
				}
			}
		}
		size_t p_start = 0, p_end = 0;
		bool   found = false;
		size_t seg_end = evs.size ();
		while (seg_end > 0) {
			size_t seg_start = seg_end - 1;
			while (seg_start > 0 && !boundary[seg_start]) {
				--seg_start;
			}
			bool has_note_on = false;
			for (size_t i = seg_start; i < seg_end; ++i) {
				if (evs[i].size >= 3 && (evs[i].data[0] & 0xf0) == 0x90 && evs[i].data[2] > 0) {
					has_note_on = true;
					break;
				}
			}
			if (has_note_on) {
				p_start = seg_start;
				p_end   = seg_end;
				found   = true;
				break;
			}
			seg_end = seg_start;
		}
		if (!found || p_start >= p_end) {
			return jsonrpc_error (id, -32000, "No capturable MIDI notes in the buffer");
		}

		const bool        phrase_rolling = (evs[p_start].rolling != 0);
		const std::string mode           = at_arg.empty () ? (phrase_rolling ? "original_time" : "playhead") : at_arg;

		Temporal::TempoMap::SharedPtr tmap = Temporal::TempoMap::use ();
		samplepos_t                   region_start = 0;
		/* trim_silence false keeps the lead-in from the start of the bar the first note was played in
		 * (only known for a phrase played while rolling); true starts the region on the first event. */
		samplecnt_t lead = 0;
		if (!trim_silence && phrase_rolling) {
			const samplepos_t        first_ts = std::max<samplepos_t> (0, evs[p_start].transport_sample);
			const Temporal::BBT_Time fbbt     = tmap->bbt_at (Temporal::timepos_t (first_ts));
			const samplepos_t        fbar     = tmap->sample_at (Temporal::BBT_Argument (fbbt.bars, 1, 0));
			lead                              = std::max<samplecnt_t> (0, first_ts - fbar);
		}
		if (mode == "original_time") {
			region_start = std::max<samplepos_t> (0, evs[p_start].transport_sample - lead);
			lead         = std::max<samplepos_t> (0, evs[p_start].transport_sample) - region_start;
		} else {
			const samplepos_t     playhead = std::max<samplepos_t> (0, sess->transport_sample ());
			const Temporal::BBT_Time bbt   = tmap->bbt_at (Temporal::timepos_t (playhead));
			const samplepos_t     bar_s    = tmap->sample_at (Temporal::BBT_Argument (bbt.bars, 1, 0));
			const samplepos_t     next_s   = tmap->sample_at (Temporal::BBT_Argument (bbt.bars + 1, 1, 0));
			region_start                   = (playhead - bar_s <= next_s - playhead) ? bar_s : next_s;
			if (region_start < 0) {
				region_start = 0;
			}
		}

		const int64_t     first_et    = evs[p_start].engine_time;
		const int64_t     last_et     = evs[p_end - 1].engine_time;
		const samplecnt_t tail        = std::max<samplecnt_t> (1, (samplecnt_t)(rate / 20));
		const samplecnt_t dur_samples = std::max<samplecnt_t> (lead + (last_et - first_et) + tail, (samplecnt_t)(rate / 10));
		const Temporal::timepos_t start_pos (region_start);
		const Temporal::timepos_t end_pos (region_start + dur_samples);
		const Temporal::timecnt_t region_length = start_pos.distance (end_pos);

		std::shared_ptr<ARDOUR::MidiSource> midi_src;
		try {
			midi_src = sess->create_midi_source_by_stealing_name (mt);
		} catch (...) {
			midi_src.reset ();
		}
		if (!midi_src) {
			return jsonrpc_error (id, -32000, "Failed to create MIDI source");
		}
		mt->mpe_prepare_source (midi_src);

		const Temporal::Beats start_beats = tmap->quarters_at (start_pos);
		size_t                written_events = 0;
		size_t                note_ons       = 0;
		{
			ARDOUR::MidiSource::WriterLock lck (midi_src->mutex ());
			midi_src->mark_streaming_midi_write_started (lck, ARDOUR::Sustained);
			for (size_t i = p_start; i < p_end; ++i) {
				const auto& e = evs[i];
				if (e.size == 0 || e.size > 3) {
					continue;
				}
				const samplepos_t ev_abs = region_start + lead + (e.engine_time - first_et);
				Temporal::Beats   rel_b  = tmap->quarters_at (Temporal::timepos_t (ev_abs)) - start_beats;
				if (rel_b < Temporal::Beats ()) {
					rel_b = Temporal::Beats ();
				}
				Evoral::Event<Temporal::Beats> bev (Evoral::LIVE_MIDI_EVENT, rel_b, e.size, const_cast<uint8_t*> (e.data), false);
				midi_src->append_event_beats (lck, bev);
				++written_events;
				if (e.size >= 3 && (e.data[0] & 0xf0) == 0x90 && e.data[2] > 0) {
					++note_ons;
				}
			}
			midi_src->mark_streaming_write_completed (lck, Temporal::timecnt_t (tmap->quarters_at (end_pos) - start_beats));
			midi_src->load_model (lck, true);
		}

		ARDOUR::SourceList srcs;
		srcs.push_back (std::dynamic_pointer_cast<ARDOUR::Source> (midi_src));
		const Temporal::timecnt_t source_start (Temporal::BeatTime);

		PBD::PropertyList whole_file_props;
		whole_file_props.add (ARDOUR::Properties::start, source_start);
		whole_file_props.add (ARDOUR::Properties::length, region_length);
		whole_file_props.add (ARDOUR::Properties::automatic, true);
		whole_file_props.add (ARDOUR::Properties::whole_file, true);
		whole_file_props.add (ARDOUR::Properties::name, PBD::basename_nosuffix (midi_src->name ()));
		whole_file_props.add (ARDOUR::Properties::opaque, sess->config.get_draw_opaque_midi_regions ());

		std::shared_ptr<ARDOUR::Region> whole_file_region = ARDOUR::RegionFactory::create (srcs, whole_file_props);
		if (!whole_file_region) {
			return jsonrpc_error (id, -32000, "Failed to create whole-file MIDI region");
		}
		PBD::PropertyList playlist_region_props;
		playlist_region_props.add (ARDOUR::Properties::name, whole_file_region->name ());
		std::shared_ptr<ARDOUR::Region> region = ARDOUR::RegionFactory::create (whole_file_region, playlist_region_props);
		if (!region) {
			return jsonrpc_error (id, -32000, "Failed to create MIDI playlist region");
		}

		sess->begin_reversible_command ("capture midi");
		playlist->clear_changes ();
		playlist->clear_owned_changes ();
		region->set_position (start_pos);
		playlist->add_region (region, start_pos, 1.0, false);
		playlist->rdiff_and_add_command (sess);
		sess->commit_reversible_command ();

		mt->capture_ring ()->clear ();

		std::ostringstream ss;
		ss << "{\"regionId\":\"" << json_escape (region->id ().to_s ())
		   << "\",\"name\":\"" << json_escape (region->name ())
		   << "\",\"trackId\":\"" << json_escape (mt->id ().to_s ())
		   << "\",\"mode\":\"" << mode
		   << "\",\"startSample\":" << region->position_sample ()
		   << ",\"lengthSamples\":" << region->length_samples ()
		   << ",\"leadInSamples\":" << lead
		   << ",\"events\":" << written_events
		   << ",\"noteOns\":" << note_ons
		   << ",\"undoable\":true}";
		return hx_result (id, string_compose ("Captured %1 MIDI note(s) into %2", note_ons, region->name ()), ss.str ());
	});
}

static bool
dispatch_hx_capture_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "midi_capture_status") {
		response = hx_guarded (id, [&] () { return hxc_capture_status (session, loop, root, id); });
	} else if (tool_name == "midi_capture") {
		response = hx_guarded (id, [&] () { return hxc_capture (session, loop, root, id); });
	} else if (tool_name == "midi_capture_clear") {
		response = hx_guarded (id, [&] () { return hxc_capture_clear (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix capture ---- */

/* ==== Hypnomix instrument tracks and SF2 loading: track_add_midi, instrument_set, sf2_load.
 * One block with its own dispatcher (dispatch_hx_inst_tool_call). All engine state changes run on
 * the UI event loop via hx_run_on_ui; interactive instrument setup prompts are suppressed. ==== */

static std::string
hx_inst_lower (const std::string& s)
{
	std::string out = s;
	for (size_t i = 0; i < out.size (); ++i) {
		out[i] = (char)std::tolower ((unsigned char)out[i]);
	}
	return out;
}

static bool
hx_inst_resolve_plugin (ARDOUR::PluginManager& manager, const std::string& spec, ARDOUR::PluginInfoPtr& resolved, std::string& err)
{
	resolved.reset ();
	err.clear ();
	if (spec.empty ()) {
		err = "Empty instrument specification";
		return false;
	}

	std::optional<ARDOUR::PluginType> req_type;
	std::string                       req_key = spec;
	const std::string::size_type      sep     = spec.find (':');
	if (sep != std::string::npos && sep > 0 && sep + 1 < spec.size ()) {
		ARDOUR::PluginType parsed_type;
		if (parse_plugin_type_token (spec.substr (0, sep), parsed_type)) {
			req_type = parsed_type;
			req_key  = spec.substr (sep + 1);
		}
	}

	std::vector<ARDOUR::PluginInfoPtr> all;
	append_all_plugin_infos (all, manager.lv2_plugin_info ());
	append_all_plugin_infos (all, manager.vst3_plugin_info ());
	append_all_plugin_infos (all, manager.au_plugin_info ());
	append_all_plugin_infos (all, manager.ladspa_plugin_info ());
	append_all_plugin_infos (all, manager.mac_vst_plugin_info ());
	append_all_plugin_infos (all, manager.lxvst_plugin_info ());
	append_all_plugin_infos (all, manager.windows_vst_plugin_info ());
	append_all_plugin_infos (all, manager.lua_plugin_info ());

	const std::string key_low = hx_inst_lower (req_key);

	/* 1. Exact unique_id match */
	std::vector<ARDOUR::PluginInfoPtr> exact_id;
	for (const auto& info : all) {
		if (!info) {
			continue;
		}
		if (req_type && info->type != *req_type) {
			continue;
		}
		if (info->unique_id == req_key) {
			exact_id.push_back (info);
		}
	}
	if (exact_id.size () == 1) {
		resolved = exact_id[0];
		return true;
	}
	if (exact_id.size () > 1) {
		for (const auto& info : exact_id) {
			if (info->is_instrument ()) {
				resolved = info;
				return true;
			}
		}
		resolved = exact_id[0];
		return true;
	}

	/* 2. Exact name match (case-insensitive) */
	std::vector<ARDOUR::PluginInfoPtr> exact_name;
	for (const auto& info : all) {
		if (!info) {
			continue;
		}
		if (req_type && info->type != *req_type) {
			continue;
		}
		if (hx_inst_lower (info->name) == key_low) {
			exact_name.push_back (info);
		}
	}
	if (exact_name.size () == 1) {
		resolved = exact_name[0];
		return true;
	}
	if (exact_name.size () > 1) {
		for (const auto& info : exact_name) {
			if (info->is_instrument ()) {
				resolved = info;
				return true;
			}
		}
		resolved = exact_name[0];
		return true;
	}

	/* 3. Substring match among instrument plugins (name or unique_id) */
	std::vector<ARDOUR::PluginInfoPtr> partial;
	for (const auto& info : all) {
		if (!info || !info->is_instrument ()) {
			continue;
		}
		if (req_type && info->type != *req_type) {
			continue;
		}
		if (hx_inst_lower (info->name).find (key_low) != std::string::npos ||
		    hx_inst_lower (info->unique_id).find (key_low) != std::string::npos) {
			partial.push_back (info);
		}
	}
	if (partial.size () == 1) {
		resolved = partial[0];
		return true;
	}
	if (partial.size () > 1) {
		err = "Ambiguous instrument '" + spec + "'; provide its exact name or URI";
		return false;
	}

	err = "Instrument plugin not found: " + spec;
	return false;
}

static std::string
hx_inst_processor_json (std::shared_ptr<ARDOUR::Route> const& route, std::shared_ptr<ARDOUR::Processor> const& proc)
{
	if (!proc) {
		return "null";
	}
	std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
	if (!pi || !pi->plugin ()) {
		return "null";
	}
	ARDOUR::PluginInfoPtr info = pi->plugin ()->get_info ();
	int                   idx  = -1;
	for (uint32_t i = 0;; ++i) {
		std::shared_ptr<ARDOUR::Processor> p = route->nth_plugin (i);
		if (!p) {
			break;
		}
		if (p == proc) {
			idx = (int)i;
			break;
		}
	}
	std::ostringstream ss;
	ss << "{\"processorId\":\"" << json_escape (proc->id ().to_s ()) << "\""
	   << ",\"pluginIndex\":" << idx
	   << ",\"name\":\"" << json_escape (info ? info->name : proc->name ()) << "\"";
	if (info) {
		ss << ",\"pluginId\":\"" << json_escape (plugin_catalog_id (info)) << "\""
		   << ",\"type\":\"" << json_escape (plugin_type_token (info->type)) << "\""
		   << ",\"uniqueId\":\"" << json_escape (info->unique_id) << "\"";
	}
	ss << ",\"enabled\":" << (proc->enabled () ? "true" : "false")
	   << ",\"active\":" << (proc->active () ? "true" : "false")
	   << "}";
	return ss.str ();
}

static std::string
hx_track_add_midi (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, {"name", "instrument", "position"}, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}

	const std::string name_in = root.get<std::string> ("params.arguments.name", "");
	const std::string inst_in = root.get<std::string> ("params.arguments.instrument", "");

	ARDOUR::PresentationInfo::order_t insert_order = ARDOUR::PresentationInfo::max_order;
	if (const auto pos_node = root.get_child_optional ("params.arguments.position")) {
		const std::string pos_raw = pos_node->get_value<std::string> ("");
		if (!pos_raw.empty () && pos_raw != "null") {
			try {
				int64_t p = std::stoll (pos_raw);
				if (p < 0) {
					return jsonrpc_error (id, -32602, "position must be >= 0");
				}
				insert_order = (ARDOUR::PresentationInfo::order_t)p;
			} catch (...) {
				return jsonrpc_error (id, -32602, "Invalid position (expected non-negative integer)");
			}
		}
	}

	ARDOUR::PluginInfoPtr inst_info;
	if (!inst_in.empty ()) {
		std::string resolve_err;
		if (!hx_inst_resolve_plugin (ARDOUR::PluginManager::instance (), inst_in, inst_info, resolve_err)) {
			return jsonrpc_error (id, -32602, resolve_err);
		}
		if (!inst_info->is_instrument ()) {
			return jsonrpc_error (id, -32602, "Plugin is not an instrument: " + inst_info->name);
		}
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 15000, [sess, id, name_in, inst_info, insert_order] () -> std::string {
		ScopedInstrumentPromptDisable suppress_prompts;
		const ARDOUR::ChanCount       midi_io (ARDOUR::DataType::MIDI, 1);
		std::list<std::shared_ptr<ARDOUR::MidiTrack>> tracks = sess->new_midi_track (
		    midi_io,
		    midi_io,
		    false,
		    inst_info,
		    static_cast<ARDOUR::Plugin::PresetRecord*> (0),
		    std::shared_ptr<ARDOUR::RouteGroup> (),
		    1,
		    name_in,
		    insert_order,
		    ARDOUR::Normal,
		    true,
		    false);

		if (tracks.empty () || !tracks.front ()) {
			return jsonrpc_error (id, -32000, "Failed to create MIDI track");
		}

		std::shared_ptr<ARDOUR::MidiTrack> mt   = tracks.front ();
		std::shared_ptr<ARDOUR::Processor> inst = mt->the_instrument ();

		std::ostringstream structured;
		structured << "{\"trackId\":\"" << json_escape (mt->id ().to_s ()) << "\""
		           << ",\"name\":\"" << json_escape (mt->name ()) << "\""
		           << ",\"type\":\"midi\""
		           << ",\"instrument\":" << hx_inst_processor_json (mt, inst)
		           << ",\"plugins\":" << plugin_list_json (mt)
		           << ",\"undoable\":false"
		           << "}";

		std::string msg = "MIDI track '" + mt->name () + "' created";
		if (inst) {
			msg += " with " + inst->name ();
		}
		return hx_result (id, msg, structured.str ());
	});
}

static std::string
hx_instrument_set (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, {"track_id", "trackId", "instrument"}, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}

	const std::string track_id = root.get<std::string> ("params.arguments.track_id",
	                                                    root.get<std::string> ("params.arguments.trackId", ""));
	if (track_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing required argument: track_id");
	}

	const auto inst_node = root.get_child_optional ("params.arguments.instrument");
	if (!inst_node) {
		return jsonrpc_error (id, -32602, "Missing required argument: instrument");
	}
	const std::string inst_in = inst_node->get_value<std::string> ("");
	const bool        remove_only = (inst_in.empty () || inst_in == "null" || inst_in == "none");

	ARDOUR::PluginInfoPtr inst_info;
	if (!remove_only) {
		std::string resolve_err;
		if (!hx_inst_resolve_plugin (ARDOUR::PluginManager::instance (), inst_in, inst_info, resolve_err)) {
			return jsonrpc_error (id, -32602, resolve_err);
		}
		if (!inst_info->is_instrument ()) {
			return jsonrpc_error (id, -32602, "Plugin is not an instrument: " + inst_info->name);
		}
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 15000, [sess, id, track_id, inst_info, remove_only] () -> std::string {
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, track_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track not found");
		}
		std::shared_ptr<ARDOUR::MidiTrack> mt = std::dynamic_pointer_cast<ARDOUR::MidiTrack> (route);
		if (!mt) {
			return jsonrpc_error (id, -32602, "Track is not a MIDI track");
		}

		ScopedInstrumentPromptDisable      suppress_prompts;
		std::shared_ptr<ARDOUR::Processor> old_inst  = mt->the_instrument ();
		std::string                        prev_json = hx_inst_processor_json (mt, old_inst);

		if (remove_only) {
			if (old_inst) {
				ARDOUR::Route::ProcessorStreams err;
				if (mt->remove_processor (old_inst, &err) != 0) {
					return jsonrpc_error (id, -32000, "Failed to remove existing instrument");
				}
			}
		} else {
			ARDOUR::PluginPtr plugin = inst_info->load (*sess);
			if (!plugin) {
				return jsonrpc_error (id, -32000, "Failed to load instrument plugin: " + inst_info->name);
			}
			std::shared_ptr<ARDOUR::Processor> new_proc (new ARDOUR::PluginInsert (*sess, *mt, plugin));
			ARDOUR::Route::ProcessorStreams    err;
			int                                rc = 0;
			if (old_inst) {
				rc = mt->replace_processor (old_inst, new_proc, &err);
			} else {
				rc = mt->add_processor (new_proc, mt->before_processor_for_index (0), &err, true);
			}
			if (rc != 0) {
				return jsonrpc_error (id, -32000, "Failed to set instrument on MIDI track");
			}
		}

		std::shared_ptr<ARDOUR::Processor> cur_inst = mt->the_instrument ();

		std::ostringstream structured;
		structured << "{\"trackId\":\"" << json_escape (mt->id ().to_s ()) << "\""
		           << ",\"trackName\":\"" << json_escape (mt->name ()) << "\""
		           << ",\"previousInstrument\":" << prev_json
		           << ",\"instrument\":" << hx_inst_processor_json (mt, cur_inst)
		           << ",\"plugins\":" << plugin_list_json (mt)
		           << ",\"undoable\":false"
		           << "}";

		std::string msg = cur_inst
		    ? ("Instrument set to '" + cur_inst->name () + "' on '" + mt->name () + "'")
		    : ("Instrument removed from '" + mt->name () + "'");
		return hx_result (id, msg, structured.str ());
	});
}

static std::string
hx_sf2_load (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, {"track_id", "trackId", "processor_id", "processorId", "path"}, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}

	const std::string track_id = root.get<std::string> ("params.arguments.track_id",
	                                                    root.get<std::string> ("params.arguments.trackId", ""));
	const std::string proc_id  = root.get<std::string> ("params.arguments.processor_id",
	                                                    root.get<std::string> ("params.arguments.processorId", ""));
	const std::string path_in  = root.get<std::string> ("params.arguments.path", "");

	if (track_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing required argument: track_id");
	}
	if (path_in.empty ()) {
		return jsonrpc_error (id, -32602, "Soundfont path is required and must point to an .sf2 or .sf3 file.");
	}

	const std::string path_low = hx_inst_lower (path_in);
	const bool        ok_ext   = (path_low.size () >= 4 && (path_low.substr (path_low.size () - 4) == ".sf2" ||
                                                          path_low.substr (path_low.size () - 4) == ".sf3"));
	if (!ok_ext) {
		return jsonrpc_error (id, -32602, "Soundfont file must have an .sf2 or .sf3 extension.");
	}
	if (!Glib::file_test (path_in, Glib::FILE_TEST_IS_REGULAR)) {
		return jsonrpc_error (id, -32602, "Soundfont file does not exist: " + path_in + ".");
	}

	/* shared with the UI-thread lambda by shared_ptr, so a timed-out wait cannot leave it with dangling references */
	struct Sf2State {
		std::shared_ptr<ARDOUR::PluginInsert> pi;
		ARDOUR::PluginPtr                     plugin;
		uint32_t                              key = 0;
		bool                                  found = false;
		std::string                           err;
	};
	std::shared_ptr<Sf2State> st (new Sf2State);
	ARDOUR::Session*          sess = &session;

	/* Step 1: resolve route, processor, and writable PATH property, and send patch:Set on the UI thread. */
	std::string set_resp = hx_run_on_ui (loop, id, 10000, [st, sess, track_id, proc_id, path_in] () -> std::string {
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, track_id);
		if (!route) {
			st->err = "Track not found";
			return "";
		}

		std::shared_ptr<ARDOUR::Processor> proc;
		if (!proc_id.empty ()) {
			for (uint32_t i = 0;; ++i) {
				std::shared_ptr<ARDOUR::Processor> p = route->nth_plugin (i);
				if (!p) {
					break;
				}
				if (p->id ().to_s () == proc_id) {
					proc = p;
					break;
				}
			}
			if (!proc) {
				/* Fallback: allow numeric plugin index as processor_id */
				bool all_digits = true;
				for (char c : proc_id) {
					if (!std::isdigit ((unsigned char)c)) {
						all_digits = false;
						break;
					}
				}
				if (all_digits) {
					try {
						proc = route->nth_plugin ((uint32_t)std::stoul (proc_id));
					} catch (...) {
					}
				}
			}
		} else {
			proc = route->the_instrument ();
		}

		if (!proc) {
			st->err = "Processor not found on track";
			return "";
		}

		st->pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
		if (!st->pi || !st->pi->plugin ()) {
			st->err = "Processor is not a plugin";
			return "";
		}
		st->plugin = st->pi->plugin ();

		const ARDOUR::Plugin::PropertyDescriptors& props = st->plugin->get_supported_properties (false);
		for (const auto& kv : props) {
			if (kv.second.datatype == ARDOUR::Variant::PATH) {
				st->key   = kv.first;
				st->found = true;
				const std::string lbl = hx_inst_lower (kv.second.label);
				if (lbl.find ("sf2") != std::string::npos || lbl.find ("soundfont") != std::string::npos) {
					break;
				}
			}
		}

		if (!st->found) {
			st->err = "Plugin does not expose a writable soundfont file property.";
			return "";
		}

		st->plugin->set_property (st->key, ARDOUR::Variant (ARDOUR::Variant::PATH, path_in));
		return "OK";
	});

	if (set_resp != "OK") {
		if (!st->err.empty ()) {
			return jsonrpc_error (id, -32602, st->err);
		}
		return set_resp;
	}

	std::shared_ptr<ARDOUR::PluginInsert> target_pi     = st->pi;
	ARDOUR::PluginPtr                     target_plugin = st->plugin;
	const uint32_t                        prop_key      = st->key;

	/* Step 2: wait for the audio thread + LV2 worker to load the SF2. The player echoes the file back
	 * (patch:Set) only when the load worked, so the property must match before we report success.
	 * read_midnam () runs on the UI thread, like the editor's own reread. */
	const auto deadline       = std::chrono::steady_clock::now () + std::chrono::milliseconds (10000);
	auto       path_seen_at   = deadline;
	bool       path_ok        = false;
	bool       midnam_updated = false;
	const bool has_midnam     = target_plugin->has_midnam ();
	while (std::chrono::steady_clock::now () < deadline) {
		std::this_thread::sleep_for (std::chrono::milliseconds (25));
		if (has_midnam && !midnam_updated) {
			const std::string r = hx_run_on_ui (loop, id, 2000, [target_plugin] () -> std::string {
				return target_plugin->read_midnam () ? "1" : "0";
			});
			midnam_updated = (r == "1");
		}
		if (!path_ok) {
			ARDOUR::Variant cur = target_plugin->get_property_value (prop_key);
			if (cur.type () == ARDOUR::Variant::PATH && cur.get_path () == path_in) {
				path_ok      = true;
				path_seen_at = std::chrono::steady_clock::now ();
			}
		}
		/* once the file is confirmed, give the preset list a short moment to arrive */
		if (path_ok && (!has_midnam || midnam_updated ||
		                std::chrono::steady_clock::now () - path_seen_at > std::chrono::milliseconds (750))) {
			break;
		}
	}
	if (!path_ok) {
		return jsonrpc_error (id, -32000, "The soundfont player did not confirm loading " + Glib::path_get_basename (path_in) + ", so it is probably not a valid soundfont file.");
	}

	/* Step 3: collect banks/presets from MidiPatchManager if exposed. */
	std::ostringstream banks_json;
	banks_json << "[";
	int  preset_count = 0;
	bool first_bank   = true;

	if (has_midnam) {
		hx_run_on_ui (loop, id, 2000, [target_plugin] () -> std::string { target_plugin->read_midnam (); return ""; });
		const std::string model = target_plugin->midnam_model ();
		if (!model.empty ()) {
			MIDI::Name::MidiPatchManager& mpm = MIDI::Name::MidiPatchManager::instance ();
			auto                          md  = mpm.master_device_by_model (model);
			if (md) {
				auto modes = md->custom_device_mode_names ();
				if (!modes.empty ()) {
					auto cns = mpm.find_channel_name_set (model, modes.front (), 0);
					if (cns) {
						for (const auto& bank : cns->patch_banks ()) {
							if (!bank) {
								continue;
							}
							if (!first_bank) {
								banks_json << ",";
							}
							first_bank = false;
							banks_json << "{\"bank\":" << bank->number ()
							           << ",\"name\":\"" << json_escape (bank->name ()) << "\""
							           << ",\"presets\":[";
							bool first_p = true;
							for (const auto& patch : bank->patch_name_list ()) {
								if (!patch) {
									continue;
								}
								if (!first_p) {
									banks_json << ",";
								}
								first_p = false;
								banks_json << "{\"program\":" << (int)patch->program_number ()
								           << ",\"bank\":" << (int)patch->bank_number ()
								           << ",\"name\":\"" << json_escape (patch->name ()) << "\"}";
								++preset_count;
							}
							banks_json << "]}";
						}
					}
				}
			}
		}
	}
	banks_json << "]";

	const std::string loaded_path = path_in; /* confirmed by the player in step 2 */

	std::ostringstream structured;
	structured << "{\"trackId\":\"" << json_escape (track_id) << "\""
	           << ",\"processorId\":\"" << json_escape (target_pi->id ().to_s ()) << "\""
	           << ",\"pluginName\":\"" << json_escape (target_plugin->name ()) << "\""
	           << ",\"path\":\"" << json_escape (loaded_path) << "\""
	           << ",\"midnamUpdated\":" << (midnam_updated ? "true" : "false")
	           << ",\"presetCount\":" << preset_count
	           << ",\"banks\":" << banks_json.str ()
	           << ",\"undoable\":false"
	           << "}";

	return hx_result (id,
	                  string_compose ("Loaded soundfont '%1' into '%2' (%3 preset(s))", Glib::path_get_basename (loaded_path), target_plugin->name (), preset_count),
	                  structured.str ());
}

static bool
dispatch_hx_inst_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "track/add_midi" || tool_name == "track_add_midi") {
		response = hx_guarded (id, [&] () { return hx_track_add_midi (session, loop, root, id); });
	} else if (tool_name == "instrument/set" || tool_name == "instrument_set") {
		response = hx_guarded (id, [&] () { return hx_instrument_set (session, loop, root, id); });
	} else if (tool_name == "sf2/load" || tool_name == "sf2_load") {
		response = hx_guarded (id, [&] () { return hx_sf2_load (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix instrument tracks and SF2 loading ---- */

/* ==== Hypnomix inline display: plugin_inline_display. Renders a plug-in's inline display off the audio thread
 * (via hx_run_on_ui), encodes the Cairo ARGB32 surface to PNG + base64, and rate-limits to at most 10 calls/s
 * per plug-in. ==== */

static std::string
hx_base64_encode (const unsigned char* data, size_t len)
{
	static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string       out;
	out.reserve (((len + 2) / 3) * 4);
	for (size_t i = 0; i < len; i += 3) {
		const uint32_t a = data[i];
		const uint32_t b = (i + 1 < len) ? data[i + 1] : 0;
		const uint32_t c = (i + 2 < len) ? data[i + 2] : 0;
		const uint32_t n = (a << 16) | (b << 8) | c;
		out.push_back (tbl[(n >> 18) & 63]);
		out.push_back (tbl[(n >> 12) & 63]);
		out.push_back ((i + 1 < len) ? tbl[(n >> 6) & 63] : '=');
		out.push_back ((i + 2 < len) ? tbl[n & 63] : '=');
	}
	return out;
}

static cairo_status_t
hx_cairo_png_write (void* closure, const unsigned char* data, unsigned int length)
{
	std::vector<unsigned char>* buf = static_cast<std::vector<unsigned char>*> (closure);
	buf->insert (buf->end (), data, data + length);
	return CAIRO_STATUS_SUCCESS;
}

static bool
hx_inline_display_rate_allow (const std::string& key)
{
	static std::mutex                                                            mu;
	static std::map<std::string, std::deque<std::chrono::steady_clock::time_point>> hits;
	const auto                                                                   now    = std::chrono::steady_clock::now ();
	const auto                                                                   window = std::chrono::milliseconds (1000);
	std::lock_guard<std::mutex>                                                  lk (mu);
	auto&                                                                        q = hits[key];
	while (!q.empty () && (now - q.front ()) >= window) {
		q.pop_front ();
	}
	if (q.size () >= 10) {
		return false;
	}
	q.push_back (now);
	return true;
}

/* GUI-free Cairo/Pango Lua bindings for rendering Lua plug-in inline displays offscreen. */
namespace HxLuaCairo {

class ImageSurface {
public:
	ImageSurface (Cairo::Format format, int width, int height)
		: _surface (Cairo::ImageSurface::create (format, width, height))
		, _ctx (Cairo::Context::create (_surface))
		, ctx (_ctx->cobj ())
	{}
	void set_as_source (Cairo::Context* c, int x, int y) { _surface->flush (); c->set_source (_surface, x, y); }
	Cairo::Context* context () { return &ctx; }
	int get_stride () const { return _surface->get_stride (); }
	int get_width () const { return _surface->get_width (); }
	int get_height () const { return _surface->get_height (); }
private:
	Cairo::RefPtr<Cairo::ImageSurface> _surface;
	Cairo::RefPtr<Cairo::Context>      _ctx;
	Cairo::Context                     ctx;
};

class PangoLayout {
public:
	PangoLayout (Cairo::Context* c, std::string font_name) {
		::PangoLayout* pl = pango_cairo_create_layout (c->cobj ());
		_layout = Glib::wrap (pl);
		Pango::FontDescription fd (font_name);
		_layout->set_font_description (fd);
	}
	std::string get_text () const { return _layout->get_text (); }
	void set_text (const std::string& text) { _layout->set_text (text); }
	void set_markup (const std::string& markup) { _layout->set_markup (markup); }
	void set_width (float width) { _layout->set_width (width * PANGO_SCALE); }
	void set_ellipsize (Pango::EllipsizeMode e) { _layout->set_ellipsize (e); }
	Pango::EllipsizeMode get_ellipsize () const { return _layout->get_ellipsize (); }
	bool is_ellipsized () const { return _layout->is_ellipsized (); }
	void set_alignment (Pango::Alignment a) { _layout->set_alignment (a); }
	Pango::Alignment get_alignment () const { return _layout->get_alignment (); }
	void set_wrap (Pango::WrapMode w) { _layout->set_wrap (w); }
	Pango::WrapMode get_wrap () const { return _layout->get_wrap (); }
	bool is_wrapped () const { return _layout->is_wrapped (); }
	int get_pixel_size (lua_State* L) {
		int w = 0, h = 0;
		_layout->get_pixel_size (w, h);
		luabridge::Stack<int>::push (L, w);
		luabridge::Stack<int>::push (L, h);
		return 2;
	}
	void show_in_cairo_context (Cairo::Context* c) { pango_cairo_show_layout (c->cobj (), _layout->gobj ()); }
	void layout_cairo_path (Cairo::Context* c) { pango_cairo_layout_path (c->cobj (), _layout->gobj ()); }
private:
	Glib::RefPtr<Pango::Layout> _layout;
};

} // namespace HxLuaCairo

static void
hx_bind_lua_cairo (lua_State* L)
{
	/* The headless engine has no gtkmm, so pangomm's wrappers are not registered yet: without this,
	 * Glib::wrap (PangoLayout*) returns null and a script using Cairo.PangoLayout crashes the engine. */
	static const bool pangomm_ready = (Pango::init (), true);
	(void) pangomm_ready;

	luabridge::getGlobalNamespace (L)
		.beginNamespace ("C")
		.registerArray <double> ("DoubleArray")
		.beginStdVector <double> ("DoubleVector")
		.endClass ()
		.endNamespace ();

	luabridge::getGlobalNamespace (L)
		.beginNamespace ("Cairo")
		.beginClass <Cairo::Context> ("Context")
		.addFunction ("save", &Cairo::Context::save)
		.addFunction ("restore", &Cairo::Context::restore)
		.addFunction ("set_operator", &Cairo::Context::set_operator)
		.addFunction ("set_source_rgb", &Cairo::Context::set_source_rgb)
		.addFunction ("set_source_rgba", &Cairo::Context::set_source_rgba)
		.addFunction ("set_line_width", &Cairo::Context::set_line_width)
		.addFunction ("set_line_cap", &Cairo::Context::set_line_cap)
		.addFunction ("set_line_join", &Cairo::Context::set_line_join)
		.addFunction ("set_dash", (void (Cairo::Context::*)(const std::vector<double>&, double))&Cairo::Context::set_dash)
		.addFunction ("unset_dash", &Cairo::Context::unset_dash)
		.addFunction ("translate", &Cairo::Context::translate)
		.addFunction ("scale", &Cairo::Context::scale)
		.addFunction ("rotate", &Cairo::Context::rotate)
		.addFunction ("begin_new_path", &Cairo::Context::begin_new_path)
		.addFunction ("begin_new_sub_path", &Cairo::Context::begin_new_sub_path)
		.addFunction ("move_to", &Cairo::Context::move_to)
		.addFunction ("line_to", &Cairo::Context::line_to)
		.addFunction ("curve_to", &Cairo::Context::curve_to)
		.addFunction ("arc", &Cairo::Context::arc)
		.addFunction ("arc_negative", &Cairo::Context::arc_negative)
		.addFunction ("rel_move_to", &Cairo::Context::rel_move_to)
		.addFunction ("rel_line_to", &Cairo::Context::rel_line_to)
		.addFunction ("rel_curve_to", &Cairo::Context::rel_curve_to)
		.addFunction ("rectangle", (void (Cairo::Context::*)(double, double, double, double))&Cairo::Context::rectangle)
		.addFunction ("close_path", &Cairo::Context::close_path)
		.addFunction ("paint", &Cairo::Context::paint)
		.addFunction ("paint_with_alpha", &Cairo::Context::paint_with_alpha)
		.addFunction ("stroke", &Cairo::Context::stroke)
		.addFunction ("stroke_preserve", &Cairo::Context::stroke_preserve)
		.addFunction ("fill", &Cairo::Context::fill)
		.addFunction ("fill_preserve", &Cairo::Context::fill_preserve)
		.addFunction ("reset_clip", &Cairo::Context::reset_clip)
		.addFunction ("clip", &Cairo::Context::clip)
		.addFunction ("clip_preserve", &Cairo::Context::clip_preserve)
		.addFunction ("set_font_size", &Cairo::Context::set_font_size)
		.addFunction ("show_text", &Cairo::Context::show_text)
		.endClass ()
		.beginNamespace ("LineCap")
		.addConst ("Butt", CAIRO_LINE_CAP_BUTT)
		.addConst ("Round", CAIRO_LINE_CAP_ROUND)
		.addConst ("Square", CAIRO_LINE_CAP_SQUARE)
		.endNamespace ()
		.beginNamespace ("LineJoin")
		.addConst ("Miter", CAIRO_LINE_JOIN_MITER)
		.addConst ("Round", CAIRO_LINE_JOIN_ROUND)
		.addConst ("Bevel", CAIRO_LINE_JOIN_BEVEL)
		.endNamespace ()
		.beginNamespace ("Operator")
		.addConst ("Clear", CAIRO_OPERATOR_CLEAR)
		.addConst ("Source", CAIRO_OPERATOR_SOURCE)
		.addConst ("Over", CAIRO_OPERATOR_OVER)
		.addConst ("Add", CAIRO_OPERATOR_ADD)
		.endNamespace ()
		.beginNamespace ("Format")
		.addConst ("ARGB32", CAIRO_FORMAT_ARGB32)
		.addConst ("RGB24", CAIRO_FORMAT_RGB24)
		.endNamespace ()
		.beginClass <HxLuaCairo::ImageSurface> ("ImageSurface")
		.addConstructor <void (*) (Cairo::Format, int, int)> ()
		.addFunction ("set_as_source", &HxLuaCairo::ImageSurface::set_as_source)
		.addFunction ("context", &HxLuaCairo::ImageSurface::context)
		.addFunction ("get_stride", &HxLuaCairo::ImageSurface::get_stride)
		.addFunction ("get_width", &HxLuaCairo::ImageSurface::get_width)
		.addFunction ("get_height", &HxLuaCairo::ImageSurface::get_height)
		.endClass ()
		.beginClass <HxLuaCairo::PangoLayout> ("PangoLayout")
		.addConstructor <void (*) (Cairo::Context*, std::string)> ()
		.addCFunction ("get_pixel_size", &HxLuaCairo::PangoLayout::get_pixel_size)
		.addFunction ("get_text", &HxLuaCairo::PangoLayout::get_text)
		.addFunction ("set_text", &HxLuaCairo::PangoLayout::set_text)
		.addFunction ("show_in_cairo_context", &HxLuaCairo::PangoLayout::show_in_cairo_context)
		.addFunction ("layout_cairo_path", &HxLuaCairo::PangoLayout::layout_cairo_path)
		.addFunction ("set_markup", &HxLuaCairo::PangoLayout::set_markup)
		.addFunction ("set_width", &HxLuaCairo::PangoLayout::set_width)
		.addFunction ("set_ellipsize", &HxLuaCairo::PangoLayout::set_ellipsize)
		.addFunction ("get_ellipsize", &HxLuaCairo::PangoLayout::get_ellipsize)
		.addFunction ("is_ellipsized", &HxLuaCairo::PangoLayout::is_ellipsized)
		.addFunction ("set_alignment", &HxLuaCairo::PangoLayout::set_alignment)
		.addFunction ("get_alignment", &HxLuaCairo::PangoLayout::get_alignment)
		.addFunction ("set_wrap", &HxLuaCairo::PangoLayout::set_wrap)
		.addFunction ("get_wrap", &HxLuaCairo::PangoLayout::get_wrap)
		.addFunction ("is_wrapped", &HxLuaCairo::PangoLayout::is_wrapped)
		.endClass ()
		.beginNamespace ("EllipsizeMode")
		.addConst ("None", Pango::ELLIPSIZE_NONE)
		.addConst ("Start", Pango::ELLIPSIZE_START)
		.addConst ("Middle", Pango::ELLIPSIZE_MIDDLE)
		.addConst ("End", Pango::ELLIPSIZE_END)
		.endNamespace ()
		.beginNamespace ("Alignment")
		.addConst ("Left", Pango::ALIGN_LEFT)
		.addConst ("Center", Pango::ALIGN_CENTER)
		.addConst ("Right", Pango::ALIGN_RIGHT)
		.endNamespace ()
		.beginNamespace ("WrapMode")
		.addConst ("Word", Pango::WRAP_WORD)
		.addConst ("Char", Pango::WRAP_CHAR)
		.addConst ("WordChar", Pango::WRAP_WORD_CHAR)
		.endNamespace ()
		.endNamespace ();
}

static std::string
hx_plugin_inline_display (ARDOUR::Session& session, PBD::EventLoop* loop, const boost::property_tree::ptree& root, const std::string& id)
{
	std::string track_id = root.get<std::string> ("params.arguments.track_id", "");
	if (track_id.empty ()) {
		track_id = root.get<std::string> ("params.arguments.trackId", "");
	}
	if (track_id.empty ()) {
		track_id = root.get<std::string> ("params.arguments.id", "");
	}
	if (track_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}

	std::string processor_id = root.get<std::string> ("params.arguments.processor_id", "");
	if (processor_id.empty ()) {
		processor_id = root.get<std::string> ("params.arguments.processorId", "");
	}
	const std::optional<int> plugin_index = get_optional_std<int> (root, "params.arguments.plugin_index")
	                                            ? get_optional_std<int> (root, "params.arguments.plugin_index")
	                                            : get_optional_std<int> (root, "params.arguments.pluginIndex");
	if (processor_id.empty () && !plugin_index) {
		return jsonrpc_error (id, -32602, "Missing processor_id");
	}

	int req_w = root.get<int> ("params.arguments.width", 200);
	int req_h = root.get<int> ("params.arguments.height", 100);
	if (req_w < 16) {
		req_w = 16;
	} else if (req_w > 1024) {
		req_w = 1024;
	}
	if (req_h < 16) {
		req_h = 16;
	} else if (req_h > 1024) {
		req_h = 1024;
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, track_id, processor_id, plugin_index, req_w, req_h, id] () -> std::string {
		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, track_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track not found");
		}

		std::shared_ptr<ARDOUR::Processor> proc;
		if (!processor_id.empty ()) {
			for (uint32_t i = 0; ; ++i) {
				std::shared_ptr<ARDOUR::Processor> p = route->nth_plugin (i);
				if (!p) {
					break;
				}
				if (p->id ().to_s () == processor_id) {
					proc = p;
					break;
				}
			}
			if (!proc) {
				/* Also allow 0-based plugin index passed as processor_id */
				char* endp = nullptr;
				long  idx  = std::strtol (processor_id.c_str (), &endp, 10);
				if (endp && *endp == '\0' && idx >= 0 && idx < 1024) {
					proc = route->nth_plugin ((uint32_t)idx);
				}
			}
		} else if (plugin_index && *plugin_index >= 0) {
			proc = route->nth_plugin ((uint32_t)*plugin_index);
		}

		if (!proc) {
			return jsonrpc_error (id, -32602, "Plug-in not found on track");
		}
		std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
		if (!pi || !pi->plugin ()) {
			return jsonrpc_error (id, -32602, "Processor is not a plug-in");
		}
		std::shared_ptr<ARDOUR::Plugin> pip = pi->plugin ();
		if (!pip->has_inline_display ()) {
			return jsonrpc_error (id, -32602, "This plug-in does not provide an inline display.");
		}
		const std::string rate_key = route->id ().to_s () + ":" + proc->id ().to_s ();
		if (!hx_inline_display_rate_allow (rate_key)) {
			return jsonrpc_error (id, -32029, "Rate limit exceeded: at most 10 inline display renders per second per plug-in.");
		}

		if (pip->get_info () && pip->get_info ()->type == ARDOUR::Lua) {
			std::shared_ptr<ARDOUR::LuaProc> lp = std::dynamic_pointer_cast<ARDOUR::LuaProc> (pip);
			if (!lp) {
				return jsonrpc_error (id, -32000, "Lua plug-in inline display is unavailable.");
			}
			LuaState lua_gui (true, true);
			lp->setup_lua_inline_gui (&lua_gui);
			lua_State* LG = lua_gui.getState ();
			hx_bind_lua_cairo (LG);
			luabridge::LuaRef lua_render = luabridge::getGlobal (LG, "render_inline");
			if (!lua_render.isFunction ()) {
				return jsonrpc_error (id, -32000, "Lua plug-in does not define render_inline.");
			}

			cairo_surface_t* full = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, req_w, req_h);
			if (!full || cairo_surface_status (full) != CAIRO_STATUS_SUCCESS) {
				if (full) {
					cairo_surface_destroy (full);
				}
				return jsonrpc_error (id, -32000, "Could not allocate image surface for Lua inline display.");
			}
			cairo_t* cr = cairo_create (full);
			int out_w = req_w;
			int out_h = req_h;
			try {
				Cairo::Context ctx (cr);
				luabridge::LuaRef rv = lua_render ((Cairo::Context*)&ctx, (uint32_t)req_w, (uint32_t)req_h);
				lua_gui.collect_garbage_step ();
				if (rv.isTable ()) {
					if (rv[1].isNumber ()) {
						int w = rv[1].cast<int> ();
						if (w > 0 && w <= req_w) {
							out_w = w;
						}
					}
					if (rv[2].isNumber ()) {
						int h = rv[2].cast<int> ();
						if (h > 0 && h <= req_h) {
							out_h = h;
						}
					}
				}
			} catch (std::exception const& e) {
				cairo_destroy (cr);
				cairo_surface_destroy (full);
				return jsonrpc_error (id, -32000, std::string ("Lua inline display error: ") + e.what ());
			} catch (...) {
				cairo_destroy (cr);
				cairo_surface_destroy (full);
				return jsonrpc_error (id, -32000, "Lua inline display failed.");
			}
			cairo_destroy (cr);
			cairo_surface_flush (full);

			cairo_surface_t* out_surf = full;
			if (out_w != req_w || out_h != req_h) {
				out_surf = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, out_w, out_h);
				cairo_t* c2 = cairo_create (out_surf);
				cairo_set_source_surface (c2, full, 0, 0);
				cairo_paint (c2);
				cairo_destroy (c2);
				cairo_surface_destroy (full);
			}

			std::vector<unsigned char> png;
			const cairo_status_t st = cairo_surface_write_to_png_stream (out_surf, hx_cairo_png_write, &png);
			cairo_surface_destroy (out_surf);
			if (st != CAIRO_STATUS_SUCCESS || png.empty ()) {
				return jsonrpc_error (id, -32000, "Failed to encode Lua inline display PNG.");
			}
			const std::string b64 = hx_base64_encode (png.data (), png.size ());
			std::ostringstream ss;
			ss << "{\"trackId\":\"" << json_escape (route->id ().to_s ()) << "\""
			   << ",\"processorId\":\"" << json_escape (proc->id ().to_s ()) << "\""
			   << ",\"pluginName\":\"" << json_escape (proc->display_name ()) << "\""
			   << ",\"width\":" << out_w
			   << ",\"height\":" << out_h
			   << ",\"mimeType\":\"image/png\""
			   << ",\"pngBase64\":\"" << b64 << "\"}";
			return hx_result (id, "Rendered inline display", ss.str ());
		}

		ARDOUR::Plugin::Display_Image_Surface* dis = pip->render_inline_display ((uint32_t)req_w, (uint32_t)req_h);
		if (!dis || !dis->data || dis->width <= 0 || dis->height <= 0) {
			return jsonrpc_error (id, -32000, "Plug-in inline display did not render an image.");
		}

		cairo_surface_t* surf = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, dis->width, dis->height);
		if (!surf || cairo_surface_status (surf) != CAIRO_STATUS_SUCCESS) {
			if (surf) {
				cairo_surface_destroy (surf);
			}
			return jsonrpc_error (id, -32000, "Could not allocate image surface for inline display.");
		}

		const int dst_stride = cairo_image_surface_get_stride (surf);
		if (dst_stride == dis->stride) {
			std::memcpy (cairo_image_surface_get_data (surf), dis->data, (size_t)dis->stride * (size_t)dis->height);
		} else {
			const unsigned char* src = dis->data;
			unsigned char*       dst = cairo_image_surface_get_data (surf);
			for (int y = 0; y < dis->height; ++y) {
				std::memcpy (dst, src, (size_t)dis->width * 4);
				src += dis->stride;
				dst += dst_stride;
			}
		}
		cairo_surface_mark_dirty (surf);

		std::vector<unsigned char> png;
		const cairo_status_t       st = cairo_surface_write_to_png_stream (surf, hx_cairo_png_write, &png);
		cairo_surface_destroy (surf);
		if (st != CAIRO_STATUS_SUCCESS || png.empty ()) {
			return jsonrpc_error (id, -32000, "Failed to encode inline display PNG.");
		}

		const std::string b64 = hx_base64_encode (png.data (), png.size ());
		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (route->id ().to_s ()) << "\""
		   << ",\"processorId\":\"" << json_escape (proc->id ().to_s ()) << "\""
		   << ",\"pluginName\":\"" << json_escape (proc->display_name ()) << "\""
		   << ",\"width\":" << dis->width
		   << ",\"height\":" << dis->height
		   << ",\"mimeType\":\"image/png\""
		   << ",\"pngBase64\":\"" << b64 << "\"}";

		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Inline display PNG\"}],\"structuredContent\":") + ss.str () + "}");
	});
}

static bool
dispatch_hx_inline_display_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const boost::property_tree::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "plugin/inline_display") {
		response = hx_guarded (id, [&] () { return hx_plugin_inline_display (session, loop, root, id); });
		return true;
	}
	return false;
}

/* ---- end of Hypnomix inline display ---- */

/* ==== Hypnomix racks (serial, RACKS_MAP step 2): rack_create, rack_list, rack_set, rack_delete.
 * One block with its own dispatcher (dispatch_hx_racks_tool_call). Stores <HypnomixRacks> in each
 * route's extra XML. Reconciles member plug-ins against Route::nth_plugin() so plugin_reorder and
 * plugin_remove keep every rack consistent (shrinking or dissolving when members leave). rack_set
 * is one undo step via RackMetaCommand. ==== */

static const char* const HX_RACKS_XML = "HypnomixRacks";

struct HxRackRecord {
	std::string              rack_id;
	std::string              name;
	bool                     enabled   = true;
	bool                     collapsed = false;
	std::vector<std::string> member_ids; /* processor IDs in route order */
};

struct HxRackResolvedMember {
	int                                plugin_index = -1;
	std::string                        processor_id;
	std::shared_ptr<ARDOUR::Processor> proc;
};

struct HxRackResolved {
	HxRackRecord                      rec;
	std::string                       track_id;
	std::vector<HxRackResolvedMember> members;
};

static std::vector<HxRackRecord>
hx_racks_read_xml (std::shared_ptr<ARDOUR::Route> const& route)
{
	std::vector<HxRackRecord> out;
	if (!route) {
		return out;
	}
	XMLNode* node = route->extra_xml (HX_RACKS_XML);
	if (!node) {
		return out;
	}
	for (XMLNode const* child : node->children ()) {
		if (!child || child->name () != "Rack") {
			continue;
		}
		HxRackRecord r;
		if (!child->get_property ("id", r.rack_id) || r.rack_id.empty ()) {
			continue;
		}
		child->get_property ("name", r.name);
		int en = 1;
		int co = 0;
		child->get_property ("enabled", en);
		child->get_property ("collapsed", co);
		r.enabled   = (en != 0);
		r.collapsed = (co != 0);
		for (XMLNode const* m : child->children ()) {
			if (!m || m->name () != "Member") {
				continue;
			}
			std::string pid;
			if (m->get_property ("processor-id", pid) && !pid.empty ()) {
				r.member_ids.push_back (pid);
			}
		}
		out.push_back (r);
	}
	return out;
}

static void
hx_racks_write_xml (std::shared_ptr<ARDOUR::Route> const& route, std::vector<HxRackRecord> const& racks)
{
	if (!route) {
		return;
	}
	XMLNode* root = new XMLNode (HX_RACKS_XML);
	root->set_property ("version", 1);
	for (HxRackRecord const& r : racks) {
		XMLNode* rn = new XMLNode ("Rack");
		rn->set_property ("id", r.rack_id);
		rn->set_property ("name", r.name);
		rn->set_property ("enabled", r.enabled ? 1 : 0);
		rn->set_property ("collapsed", r.collapsed ? 1 : 0);
		for (std::string const& pid : r.member_ids) {
			XMLNode* mn = new XMLNode ("Member");
			mn->set_property ("processor-id", pid);
			rn->add_child_nocopy (*mn);
		}
		root->add_child_nocopy (*rn);
	}
	route->add_extra_xml (*root);
}

/* Reconcile stored racks on a route against its live plug-in list.
 * - Drops any member whose processor no longer exists on the route.
 * - Orders remaining members by their current plugin index.
 * - If plugin_reorder broke contiguity, keeps the longest contiguous run (earliest on tie).
 * - Dissolves any rack with 0 remaining members.
 * Persists back to extra XML if anything changed. */
static std::vector<HxRackResolved>
hx_racks_reconcile_route (ARDOUR::Session& sess, std::shared_ptr<ARDOUR::Route> const& route, bool* changed_out = nullptr)
{
	std::vector<HxRackResolved> resolved;
	if (changed_out) {
		*changed_out = false;
	}
	if (!route) {
		return resolved;
	}

	std::map<std::string, HxRackResolvedMember> live;
	for (uint32_t i = 0;; ++i) {
		std::shared_ptr<ARDOUR::Processor> p = route->nth_plugin (i);
		if (!p) {
			break;
		}
		HxRackResolvedMember m;
		m.plugin_index     = (int)i;
		m.processor_id     = p->id ().to_s ();
		m.proc             = p;
		live[m.processor_id] = m;
	}

	std::vector<HxRackRecord> stored = hx_racks_read_xml (route);
	if (stored.empty ()) {
		return resolved;
	}

	std::vector<HxRackRecord> updated;
	bool                      dirty = false;

	for (HxRackRecord const& r : stored) {
		std::vector<HxRackResolvedMember> present;
		std::set<std::string>             seen;
		for (std::string const& pid : r.member_ids) {
			if (seen.count (pid)) {
				dirty = true;
				continue;
			}
			auto it = live.find (pid);
			if (it == live.end ()) {
				dirty = true;
				continue;
			}
			seen.insert (pid);
			present.push_back (it->second);
		}

		if (present.empty ()) {
			dirty = true;
			continue;
		}

		std::sort (present.begin (), present.end (), [] (HxRackResolvedMember const& a, HxRackResolvedMember const& b) {
			return a.plugin_index < b.plugin_index;
		});

		/* Keep the longest contiguous run (earliest on tie) so racks stay contiguous after reorder. */
		size_t best_start = 0;
		size_t best_len   = 1;
		size_t cur_start  = 0;
		for (size_t i = 1; i < present.size (); ++i) {
			if (present[i].plugin_index == present[i - 1].plugin_index + 1) {
				size_t len = i - cur_start + 1;
				if (len > best_len) {
					best_start = cur_start;
					best_len   = len;
				}
			} else {
				cur_start = i;
			}
		}

		std::vector<HxRackResolvedMember> kept (present.begin () + best_start, present.begin () + best_start + best_len);
		if (kept.size () != present.size ()) {
			dirty = true;
		}

		HxRackRecord nr = r;
		nr.member_ids.clear ();
		for (auto const& m : kept) {
			nr.member_ids.push_back (m.processor_id);
		}
		if (nr.member_ids != r.member_ids) {
			dirty = true;
		}

		updated.push_back (nr);

		HxRackResolved rr;
		rr.rec      = nr;
		rr.track_id = route->id ().to_s ();
		rr.members  = kept;
		resolved.push_back (rr);
	}

	if (dirty) {
		hx_racks_write_xml (route, updated);
		sess.set_dirty ();
		if (changed_out) {
			*changed_out = true;
		}
	}
	return resolved;
}

static std::string
hx_rack_json (HxRackResolved const& rr)
{
	std::ostringstream ss;
	ss << "{\"rackId\":\"" << json_escape (rr.rec.rack_id) << "\""
	   << ",\"name\":\"" << json_escape (rr.rec.name) << "\""
	   << ",\"trackId\":\"" << json_escape (rr.track_id) << "\""
	   << ",\"enabled\":" << (rr.rec.enabled ? "true" : "false")
	   << ",\"collapsed\":" << (rr.rec.collapsed ? "true" : "false")
	   << ",\"parallel\":false"
	   << ",\"memberPluginIndices\":[";
	for (size_t i = 0; i < rr.members.size (); ++i) {
		ss << (i ? "," : "") << rr.members[i].plugin_index;
	}
	ss << "],\"members\":[";
	for (size_t i = 0; i < rr.members.size (); ++i) {
		auto const& m = rr.members[i];
		ss << (i ? "," : "")
		   << "{\"pluginIndex\":" << m.plugin_index
		   << ",\"processorId\":\"" << json_escape (m.processor_id) << "\""
		   << ",\"name\":\"" << json_escape (m.proc ? m.proc->name () : "") << "\""
		   << ",\"enabled\":" << (m.proc && m.proc->enabled () ? "true" : "false")
		   << ",\"active\":" << (m.proc && m.proc->active () ? "true" : "false")
		   << "}";
	}
	ss << "]}";
	return ss.str ();
}

static bool
hx_racks_find_by_id (ARDOUR::Session& sess, std::string const& rack_id, std::shared_ptr<ARDOUR::Route>& out_route, HxRackResolved& out_rack)
{
	std::shared_ptr<ARDOUR::RouteList const> routes = sess.get_routes ();
	if (!routes) {
		return false;
	}
	for (auto const& r : *routes) {
		if (!r) {
			continue;
		}
		std::vector<HxRackResolved> racks = hx_racks_reconcile_route (sess, r);
		for (auto const& rr : racks) {
			if (rr.rec.rack_id == rack_id) {
				out_route = r;
				out_rack  = rr;
				return true;
			}
		}
	}
	return false;
}

class RackMetaCommand : public PBD::Command
{
public:
	struct Snapshot {
		std::string                            name;
		bool                                   enabled   = true;
		bool                                   collapsed = false;
		std::vector<std::pair<std::string, bool>> member_active;
	};

	RackMetaCommand (ARDOUR::Session& sess, std::shared_ptr<ARDOUR::Route> route, std::string rack_id, Snapshot before, Snapshot after)
		: PBD::Command ("rack set")
		, _session (sess)
		, _route (route)
		, _rack_id (std::move (rack_id))
		, _before (std::move (before))
		, _after (std::move (after))
	{}

	~RackMetaCommand ()
	{
		drop_references ();
	}

	void operator() ()
	{
		apply (_after);
	}

	void undo ()
	{
		apply (_before);
	}

	XMLNode& get_state () const
	{
		return *new XMLNode ("RackMetaCommand");
	}

private:
	void apply (Snapshot const& snap)
	{
		std::shared_ptr<ARDOUR::Route> route = _route.lock ();
		if (!route) {
			return;
		}
		std::vector<HxRackRecord> racks = hx_racks_read_xml (route);
		for (auto& r : racks) {
			if (r.rack_id == _rack_id) {
				r.name      = snap.name;
				r.enabled   = snap.enabled;
				r.collapsed = snap.collapsed;
				break;
			}
		}
		hx_racks_write_xml (route, racks);

		std::map<std::string, std::shared_ptr<ARDOUR::PluginInsert>> live;
		for (uint32_t i = 0;; ++i) {
			std::shared_ptr<ARDOUR::Processor> p = route->nth_plugin (i);
			if (!p) {
				break;
			}
			std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (p);
			if (pi) {
				live[p->id ().to_s ()] = pi;
			}
		}
		for (auto const& kv : snap.member_active) {
			auto it = live.find (kv.first);
			if (it != live.end () && it->second) {
				if (kv.second) {
					it->second->activate ();
				} else {
					it->second->deactivate ();
				}
			}
		}
		_session.set_dirty ();
	}

	ARDOUR::Session&             _session;
	std::weak_ptr<ARDOUR::Route> _route;
	std::string                  _rack_id;
	Snapshot                     _before;
	Snapshot                     _after;
};

static std::string
hx_rack_create (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId", "name", "plugin_indices", "pluginIndices" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const pt::ptree* tid_node = hx_arg_node (root, { "track_id", "trackId" });
	const std::string track_id = tid_node ? tid_node->get_value<std::string> ("") : "";
	if (track_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	const pt::ptree* name_node = hx_arg_node (root, { "name" });
	const std::string name     = name_node ? name_node->get_value<std::string> ("") : "";
	if (name.empty ()) {
		return jsonrpc_error (id, -32602, "Missing rack name");
	}
	if (name.size () > 200) {
		return jsonrpc_error (id, -32602, "Rack name is too long (max 200 characters)");
	}
	const pt::ptree* idx_node = hx_arg_node (root, { "plugin_indices", "pluginIndices" });
	if (!idx_node || idx_node->empty ()) {
		return jsonrpc_error (id, -32602, "Missing plugin_indices: provide one or more contiguous plug-in indices");
	}

	std::vector<int> indices;
	for (auto const& kv : *idx_node) {
		if (!kv.first.empty ()) {
			return jsonrpc_error (id, -32602, "plugin_indices must be an array of integers");
		}
		try {
			const std::string raw = kv.second.get_value<std::string> ();
			size_t            pos = 0;
			int               v   = std::stoi (raw, &pos);
			if (pos != raw.size () || v < 0) {
				return jsonrpc_error (id, -32602, "Each plug-in index must be a non-negative integer");
			}
			indices.push_back (v);
		} catch (...) {
			return jsonrpc_error (id, -32602, "Each plug-in index must be a non-negative integer");
		}
	}
	if (indices.empty ()) {
		return jsonrpc_error (id, -32602, "plugin_indices must not be empty");
	}

	std::sort (indices.begin (), indices.end ());
	for (size_t i = 1; i < indices.size (); ++i) {
		if (indices[i] == indices[i - 1]) {
			return jsonrpc_error (id, -32602, "Duplicate plug-in index in plugin_indices");
		}
		if (indices[i] != indices[i - 1] + 1) {
			return jsonrpc_error (id, -32602, "Rack plug-ins must be contiguous on the track; the given indices have a gap.");
		}
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, id, track_id, name, indices] () -> std::string {
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, track_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track not found");
		}

		std::vector<HxRackResolved> existing = hx_racks_reconcile_route (*sess, route);
		std::set<std::string>       claimed;
		std::set<std::string>       used_ids;
		for (auto const& er : existing) {
			used_ids.insert (er.rec.rack_id);
			for (auto const& pid : er.rec.member_ids) {
				claimed.insert (pid);
			}
		}

		std::vector<std::string> member_ids;
		for (int idx : indices) {
			std::shared_ptr<ARDOUR::Processor> proc = route->nth_plugin ((uint32_t)idx);
			if (!proc) {
				return jsonrpc_error (id, -32602, string_compose ("Plug-in at index %1 not found on track", idx));
			}
			const std::string pid = proc->id ().to_s ();
			if (claimed.count (pid)) {
				return jsonrpc_error (id, -32602, string_compose ("Plug-in at index %1 already belongs to another rack", idx));
			}
			member_ids.push_back (pid);
		}

		std::string rack_id;
		for (int n = 1;; ++n) {
			std::string cand = string_compose ("r-%1-%2", route->id ().to_s (), n);
			if (!used_ids.count (cand)) {
				rack_id = cand;
				break;
			}
		}

		std::vector<HxRackRecord> stored = hx_racks_read_xml (route);
		HxRackRecord              rec;
		rec.rack_id    = rack_id;
		rec.name       = name;
		rec.enabled    = true;
		rec.collapsed  = false;
		rec.member_ids = member_ids;
		stored.push_back (rec);
		hx_racks_write_xml (route, stored);
		sess->set_dirty ();

		std::vector<HxRackResolved> after = hx_racks_reconcile_route (*sess, route);
		for (auto const& rr : after) {
			if (rr.rec.rack_id == rack_id) {
				std::string st = hx_rack_json (rr);
				st.insert (st.size () - 1, ",\"undoable\":false");
				return hx_result (id, string_compose ("Created rack \"%1\" with %2 plug-in(s)", name, rr.members.size ()), st);
			}
		}
		return jsonrpc_error (id, -32603, "Failed to read back created rack");
	});
}

static std::string
hx_rack_list (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const pt::ptree* tid_node = hx_arg_node (root, { "track_id", "trackId" });
	const std::string track_id = tid_node ? tid_node->get_value<std::string> ("") : "";

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, id, track_id] () -> std::string {
		std::vector<HxRackResolved> all;
		if (!track_id.empty ()) {
			std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, track_id);
			if (!route) {
				return jsonrpc_error (id, -32602, "Track not found");
			}
			all = hx_racks_reconcile_route (*sess, route);
		} else {
			std::shared_ptr<ARDOUR::RouteList const> routes = sess->get_routes ();
			if (routes) {
				for (auto const& r : *routes) {
					if (!r) {
						continue;
					}
					std::vector<HxRackResolved> rr = hx_racks_reconcile_route (*sess, r);
					all.insert (all.end (), rr.begin (), rr.end ());
				}
			}
		}

		std::ostringstream ss;
		ss << "{\"racks\":[";
		for (size_t i = 0; i < all.size (); ++i) {
			ss << (i ? "," : "") << hx_rack_json (all[i]);
		}
		ss << "]}";
		return hx_result (id, string_compose ("%1 rack(s)", all.size ()), ss.str ());
	});
}

static std::string
hx_rack_set (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "rack_id", "rackId", "name", "enabled", "collapsed" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const pt::ptree* rid_node = hx_arg_node (root, { "rack_id", "rackId" });
	const std::string rack_id = rid_node ? rid_node->get_value<std::string> ("") : "";
	if (rack_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing rack_id");
	}

	std::optional<std::string> new_name;
	if (const pt::ptree* n = hx_arg_node (root, { "name" })) {
		std::string v = n->get_value<std::string> ("");
		if (v.empty ()) {
			return jsonrpc_error (id, -32602, "Rack name must not be empty");
		}
		if (v.size () > 200) {
			return jsonrpc_error (id, -32602, "Rack name is too long (max 200 characters)");
		}
		new_name = v;
	}
	std::optional<bool> new_enabled;
	if (const pt::ptree* n = hx_arg_node (root, { "enabled" })) {
		try {
			new_enabled = n->get_value<bool> ();
		} catch (...) {
			return jsonrpc_error (id, -32602, "enabled must be a boolean");
		}
	}
	std::optional<bool> new_collapsed;
	if (const pt::ptree* n = hx_arg_node (root, { "collapsed" })) {
		try {
			new_collapsed = n->get_value<bool> ();
		} catch (...) {
			return jsonrpc_error (id, -32602, "collapsed must be a boolean");
		}
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, id, rack_id, new_name, new_enabled, new_collapsed] () -> std::string {
		std::shared_ptr<ARDOUR::Route> route;
		HxRackResolved                 rr;
		if (!hx_racks_find_by_id (*sess, rack_id, route, rr)) {
			return jsonrpc_error (id, -32602, "Rack not found");
		}

		RackMetaCommand::Snapshot before;
		before.name      = rr.rec.name;
		before.enabled   = rr.rec.enabled;
		before.collapsed = rr.rec.collapsed;
		for (auto const& m : rr.members) {
			before.member_active.push_back ({ m.processor_id, m.proc ? m.proc->active () : true });
		}

		RackMetaCommand::Snapshot after = before;
		if (new_name) {
			after.name = *new_name;
		}
		if (new_enabled) {
			after.enabled = *new_enabled;
			for (auto& kv : after.member_active) {
				kv.second = *new_enabled;
			}
		}
		if (new_collapsed) {
			after.collapsed = *new_collapsed;
		}

		const bool changed = (before.name != after.name || before.enabled != after.enabled ||
		                      before.collapsed != after.collapsed || before.member_active != after.member_active);

		if (changed) {
			RackMetaCommand* cmd = new RackMetaCommand (*sess, route, rack_id, before, after);
			(*cmd) ();
			sess->begin_reversible_command ("rack set");
			sess->add_command (cmd);
			sess->commit_reversible_command ();
		}

		std::shared_ptr<ARDOUR::Route> route2;
		HxRackResolved                 rr2;
		if (!hx_racks_find_by_id (*sess, rack_id, route2, rr2)) {
			return jsonrpc_error (id, -32603, "Rack disappeared after update");
		}
		std::string st = hx_rack_json (rr2);
		st.insert (st.size () - 1, std::string (",\"undoable\":") + (changed ? "true" : "false"));
		return hx_result (id, changed ? string_compose ("Updated rack \"%1\"; one undo step", rr2.rec.name) : "Rack unchanged", st);
	});
}

static std::string
hx_rack_delete (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "rack_id", "rackId", "keep_plugins", "keepPlugins", "confirm" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const pt::ptree* rid_node = hx_arg_node (root, { "rack_id", "rackId" });
	const std::string rack_id = rid_node ? rid_node->get_value<std::string> ("") : "";
	if (rack_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing rack_id");
	}

	bool keep_plugins = true;
	if (const pt::ptree* n = hx_arg_node (root, { "keep_plugins", "keepPlugins" })) {
		try {
			keep_plugins = n->get_value<bool> ();
		} catch (...) {
			return jsonrpc_error (id, -32602, "keep_plugins must be a boolean");
		}
	}
	bool confirm = false;
	if (const pt::ptree* n = hx_arg_node (root, { "confirm" })) {
		try {
			confirm = n->get_value<bool> ();
		} catch (...) {
			return jsonrpc_error (id, -32602, "confirm must be a boolean");
		}
	}

	if (!keep_plugins && !confirm) {
		return jsonrpc_error (id, -32602, "Deleting a rack's plug-ins requires confirm: true");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, id, rack_id, keep_plugins] () -> std::string {
		std::shared_ptr<ARDOUR::Route> route;
		HxRackResolved                 rr;
		if (!hx_racks_find_by_id (*sess, rack_id, route, rr)) {
			return jsonrpc_error (id, -32602, "Rack not found");
		}

		std::vector<HxRackRecord> stored = hx_racks_read_xml (route);
		std::vector<HxRackRecord> kept;
		for (auto const& r : stored) {
			if (r.rack_id != rack_id) {
				kept.push_back (r);
			}
		}
		hx_racks_write_xml (route, kept);

		int removed_plugins = 0;
		if (!keep_plugins) {
			for (auto const& m : rr.members) {
				if (m.proc && route->remove_processor (m.proc) == 0) {
					++removed_plugins;
				}
			}
		}
		sess->set_dirty ();

		std::ostringstream ss;
		ss << "{\"deleted\":true"
		   << ",\"rackId\":\"" << json_escape (rack_id) << "\""
		   << ",\"trackId\":\"" << json_escape (rr.track_id) << "\""
		   << ",\"keptPlugins\":" << (keep_plugins ? "true" : "false")
		   << ",\"removedPlugins\":" << removed_plugins
		   << ",\"undoable\":false}";
		return hx_result (id, keep_plugins ? string_compose ("Unwrapped rack \"%1\" (kept plug-ins)", rr.rec.name) : string_compose ("Deleted rack \"%1\" and %2 plug-in(s)", rr.rec.name, removed_plugins), ss.str ());
	});
}

static bool
dispatch_hx_racks_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "rack/create") {
		response = hx_guarded (id, [&] () { return hx_rack_create (session, loop, root, id); });
	} else if (tool_name == "rack/list") {
		response = hx_guarded (id, [&] () { return hx_rack_list (session, loop, root, id); });
	} else if (tool_name == "rack/set") {
		response = hx_guarded (id, [&] () { return hx_rack_set (session, loop, root, id); });
	} else if (tool_name == "rack/delete") {
		response = hx_guarded (id, [&] () { return hx_rack_delete (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix racks ---- */


/* ==== Hypnomix: plug-in files (plugin_get_files, plugin_set_file) ====
 * Sets and lists an LV2 plug-in's patch:writable / patch:readable atom:Path
 * properties by URI.
 *
 * Audio-thread safety: LV2Plugin::handle_property_change runs on the audio
 * thread (inside connect_and_run) and emits Plugin::PropertyChanged there.
 * The waiter connects a PBD::ScopedConnection BEFORE sending patch:Get /
 * patch:Set; the slot ONLY increments a std::atomic<uint32_t> counter (no
 * mutex, no allocation, no logging, no blocking). The service thread polls
 * the atomic counter with short sleeps and calls get_property_value() only
 * after an echo is observed. The ScopedConnection is disconnected before
 * returning (and on any exception).
 *
 * Multi-instance inserts: set_property is sent to pi->plugin () (instance 0);
 * when instance 0 echoes PropertyChanged, PluginInsert::property_changed_externally
 * forwards set_property to all slave instances.
 * ==== */

static std::string
hx_plugfile_uri_for_key (uint32_t key)
{
#ifdef LV2_SUPPORT
	const char* u = ARDOUR::URIMap::instance ().id_to_uri (key);
	if (u) {
		return std::string (u);
	}
#endif
	return std::string ();
}

static bool
hx_plugfile_lookup_plugin (ARDOUR::Session& session,
                           const std::string& route_id,
                           int plugin_index,
                           const std::string& id,
                           std::shared_ptr<ARDOUR::Plugin>& out_plugin,
                           std::string& err_json)
{
	if (route_id.empty ()) {
		err_json = jsonrpc_error (id, -32602, "Missing route id");
		return false;
	}
	if (plugin_index < 0) {
		err_json = jsonrpc_error (id, -32602, "Invalid pluginIndex (expected >= 0)");
		return false;
	}
	std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		err_json = jsonrpc_error (id, -32602, "Route not found");
		return false;
	}
	std::shared_ptr<ARDOUR::Processor> proc = route->nth_plugin (plugin_index);
	if (!proc) {
		err_json = jsonrpc_error (id, -32602, "Plugin not found");
		return false;
	}
	std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
	if (!pi) {
		err_json = jsonrpc_error (id, -32602, "Processor is not a plugin");
		return false;
	}
	out_plugin = pi->plugin ();
	if (!out_plugin) {
		err_json = jsonrpc_error (id, -32602, "Plugin instance unavailable");
		return false;
	}
	return true;
}

static std::string
hx_plugin_get_files (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string route_id     = root.get<std::string> ("params.arguments.id", "");
	const int         plugin_index = root.get<int> ("params.arguments.pluginIndex", -1);
	int               timeout_ms   = root.get<int> ("params.arguments.timeoutMs", 500);
	if (timeout_ms < 0) {
		timeout_ms = 0;
	} else if (timeout_ms > 5000) {
		timeout_ms = 5000;
	}

	std::shared_ptr<ARDOUR::Plugin> pip;
	std::string err_json;
	if (!hx_plugfile_lookup_plugin (session, route_id, plugin_index, id, pip, err_json)) {
		return err_json;
	}

	struct PathProp {
		uint32_t    key;
		std::string uri;
		std::string label;
		bool        writable;
	};
	std::vector<PathProp> props;

	const ARDOUR::Plugin::PropertyDescriptors& rw = pip->get_supported_properties (false);
	for (const auto& kv : rw) {
		if (kv.second.datatype == ARDOUR::Variant::PATH) {
			std::string u = hx_plugfile_uri_for_key (kv.first);
			if (!u.empty ()) {
				props.push_back ({ kv.first, u, kv.second.label, true });
			}
		}
	}
	const ARDOUR::Plugin::PropertyDescriptors& ro = pip->get_supported_properties (true);
	for (const auto& kv : ro) {
		if (kv.second.datatype == ARDOUR::Variant::PATH) {
			std::string u = hx_plugfile_uri_for_key (kv.first);
			if (!u.empty ()) {
				props.push_back ({ kv.first, u, kv.second.label, false });
			}
		}
	}

	if (!props.empty () && timeout_ms > 0) {
		auto seen = std::make_shared<std::atomic<uint32_t>> (0);
		PBD::ScopedConnection conn;
		pip->PropertyChanged.connect_same_thread (
			conn,
			[seen] (uint32_t, ARDOUR::Variant const&) {
				/* Audio thread: lock-free atomic increment only. */
				seen->fetch_add (1, std::memory_order_release);
			});

		hx_run_on_ui (loop, id, 5000, [pip] () -> std::string {
			pip->announce_property_values ();
			return std::string ();
		});

		const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (timeout_ms);
		const uint32_t target = static_cast<uint32_t> (props.size ());
		while (!hx_stopping.load (std::memory_order_acquire) && std::chrono::steady_clock::now () < deadline) {
			if (seen->load (std::memory_order_acquire) >= target) {
				break;
			}
			std::this_thread::sleep_for (std::chrono::milliseconds (5));
		}
		conn.disconnect ();
	}

	std::ostringstream ss;
	ss << "{\"id\":\"" << json_escape (route_id) << "\""
	   << ",\"pluginIndex\":" << plugin_index
	   << ",\"files\":[";
	for (size_t i = 0; i < props.size (); ++i) {
		if (i > 0) {
			ss << ",";
		}
		const ARDOUR::Variant v = pip->get_property_value (props[i].key);
		ss << "{\"uri\":\"" << json_escape (props[i].uri) << "\""
		   << ",\"label\":\"" << json_escape (props[i].label) << "\""
		   << ",\"writable\":" << (props[i].writable ? "true" : "false")
		   << ",\"value\":";
		if (v.type () == ARDOUR::Variant::PATH && !v.get_path ().empty ()) {
			ss << "\"" << json_escape (v.get_path ()) << "\"";
		} else {
			ss << "null";
		}
		ss << "}";
	}
	ss << "]}";
	return jsonrpc_result (id, ss.str ());
}

static std::string
hx_plugin_set_file (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	const std::string route_id     = root.get<std::string> ("params.arguments.id", "");
	const int         plugin_index = root.get<int> ("params.arguments.pluginIndex", -1);
	const std::string prop_uri     = root.get<std::string> ("params.arguments.property", "");
	const std::string path         = root.get<std::string> ("params.arguments.path", "");
	int               timeout_ms   = root.get<int> ("params.arguments.timeoutMs", 10000);
	if (timeout_ms < 1) {
		timeout_ms = 1;
	} else if (timeout_ms > 60000) {
		timeout_ms = 60000;
	}

	std::shared_ptr<ARDOUR::Plugin> pip;
	std::string err_json;
	if (!hx_plugfile_lookup_plugin (session, route_id, plugin_index, id, pip, err_json)) {
		return err_json;
	}

	if (prop_uri.empty ()) {
		return jsonrpc_error (id, -32602, "Missing property URI");
	}
	if (path.empty ()) {
		return jsonrpc_error (id, -32602, "Missing file path");
	}
	if (!Glib::path_is_absolute (path)) {
		return jsonrpc_error (id, -32602, "File path must be absolute");
	}
	/* LV2Plugin::set_property forges patch:Set into a PATH_MAX stack buffer; leave headroom for atom headers. */
	const size_t max_path_len = (PATH_MAX > 256) ? static_cast<size_t> (PATH_MAX - 256) : 256;
	if (path.size () >= max_path_len) {
		return jsonrpc_error (id, -32602, "File path exceeds maximum supported length");
	}
	if (!Glib::file_test (path, Glib::FILE_TEST_EXISTS) || Glib::file_test (path, Glib::FILE_TEST_IS_DIR) || g_access (path.c_str (), R_OK) != 0) {
		return jsonrpc_error (id, -32602, "File does not exist or is not readable: " + path);
	}

	const ARDOUR::Plugin::PropertyDescriptors& rw = pip->get_supported_properties (false);
	uint32_t target_key = 0;
	bool     found_prop = false;
	std::vector<std::string> available_uris;
	for (const auto& kv : rw) {
		if (kv.second.datatype == ARDOUR::Variant::PATH) {
			std::string u = hx_plugfile_uri_for_key (kv.first);
			if (!u.empty ()) {
				available_uris.push_back (u);
				if (u == prop_uri) {
					target_key = kv.first;
					found_prop = true;
				}
			}
		}
	}
	if (!found_prop) {
		std::ostringstream msg;
		msg << "Property '" << prop_uri << "' is not a writable path property on this plug-in (available: ";
		if (available_uris.empty ()) {
			msg << "none";
		} else {
			for (size_t i = 0; i < available_uris.size (); ++i) {
				if (i > 0) {
					msg << ", ";
				}
				msg << available_uris[i];
			}
		}
		msg << ")";
		return jsonrpc_error (id, -32602, msg.str ());
	}

	const auto t0       = std::chrono::steady_clock::now ();
	const auto deadline = t0 + std::chrono::milliseconds (timeout_ms);
	auto       echoes   = std::make_shared<std::atomic<uint32_t>> (0);

	PBD::ScopedConnection conn;
	pip->PropertyChanged.connect_same_thread (
		conn,
		[echoes, target_key] (uint32_t k, ARDOUR::Variant const&) {
			/* Audio thread: lock-free atomic increment only. */
			if (k == target_key) {
				echoes->fetch_add (1, std::memory_order_release);
			}
		});

	hx_run_on_ui (loop, id, 5000, [pip, target_key, path] () -> std::string {
		pip->set_property (target_key, ARDOUR::Variant (ARDOUR::Variant::PATH, path));
		return std::string ();
	});

	uint32_t    last_seen      = 0;
	bool        confirmed      = false;
	bool        announced_once = false;
	std::string reported_value;

	while (!hx_stopping.load (std::memory_order_acquire)) {
		const uint32_t cur = echoes->load (std::memory_order_acquire);
		if (cur != last_seen) {
			last_seen = cur;
			const ARDOUR::Variant v = pip->get_property_value (target_key);
			if (v.type () == ARDOUR::Variant::PATH && v.get_path () == path) {
				reported_value = v.get_path ();
				confirmed      = true;
				break;
			}
		}
		const auto now = std::chrono::steady_clock::now ();
		if (now >= deadline) {
			break;
		}
		/* Fallback for plug-ins that only answer patch:Get rather than echoing patch:Set. */
		if (!announced_once && cur == 0 && (now - t0) >= std::chrono::milliseconds (200)) {
			announced_once = true;
			hx_run_on_ui (loop, id, 2000, [pip] () -> std::string {
				pip->announce_property_values ();
				return std::string ();
			});
		}
		std::this_thread::sleep_for (std::chrono::milliseconds (5));
	}

	conn.disconnect ();

	if (!confirmed) {
		std::ostringstream msg;
		msg << "plug-in did not confirm the file in " << timeout_ms << " ms";
		return jsonrpc_error (id, -32001, msg.str ());
	}

	const long long waited_ms = std::chrono::duration_cast<std::chrono::milliseconds> (
		std::chrono::steady_clock::now () - t0).count ();

	std::ostringstream ss;
	ss << "{\"id\":\"" << json_escape (route_id) << "\""
	   << ",\"pluginIndex\":" << plugin_index
	   << ",\"property\":\"" << json_escape (prop_uri) << "\""
	   << ",\"path\":\"" << json_escape (path) << "\""
	   << ",\"confirmed\":true"
	   << ",\"value\":\"" << json_escape (reported_value) << "\""
	   << ",\"waitedMs\":" << waited_ms << "}";
	return jsonrpc_result (id, ss.str ());
}

static bool
dispatch_hx_plugfile_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "plugin/get_files") {
		response = hx_guarded (id, [&] () { return hx_plugin_get_files (session, loop, root, id); });
	} else if (tool_name == "plugin/set_file") {
		response = hx_guarded (id, [&] () { return hx_plugin_set_file (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix plug-in files ---- */

/* ==== Hypnomix Consolidate (r22-eng-consolidate): region_consolidate, region_unconsolidate ==== */

static bool
hx_parse_consolidate_pos (const pt::ptree& args, const std::string& prefix, samplepos_t& out_sample)
{
	if (auto smp = args.get_optional<int64_t> (prefix)) {
		out_sample = (samplepos_t) *smp;
		return true;
	}
	if (auto bar_opt = args.get_optional<int32_t> (prefix + "_bar")) {
		const int32_t bar  = *bar_opt;
		const int32_t beat = args.get<int32_t> (prefix + "_beat", 1);
		const int32_t tick = args.get<int32_t> (prefix + "_tick", 0);
		if (bar < 1 || beat < 1 || tick < 0) {
			return false;
		}
		out_sample = Temporal::TempoMap::use ()->sample_at (Temporal::BBT_Argument (bar, beat, tick));
		return true;
	}
	if (auto bbt_node = args.get_child_optional (prefix + "_bbt")) {
		if (auto bbt_str = bbt_node->get_value_optional<std::string> (); bbt_str && !bbt_str->empty () && bbt_node->empty ()) {
			int32_t bar = 1, beat = 1, tick = 0;
			if (std::sscanf (bbt_str->c_str (), "%d|%d|%d", &bar, &beat, &tick) >= 1 && bar >= 1 && beat >= 1 && tick >= 0) {
				out_sample = Temporal::TempoMap::use ()->sample_at (Temporal::BBT_Argument (bar, beat, tick));
				return true;
			}
			return false;
		}
		if (auto bar_opt = bbt_node->get_optional<int32_t> ("bar")) {
			const int32_t bar  = *bar_opt;
			const int32_t beat = bbt_node->get<int32_t> ("beat", 1);
			const int32_t tick = bbt_node->get<int32_t> ("ticks", bbt_node->get<int32_t> ("tick", 0));
			if (bar < 1 || beat < 1 || tick < 0) {
				return false;
			}
			out_sample = Temporal::TempoMap::use ()->sample_at (Temporal::BBT_Argument (bar, beat, tick));
			return true;
		}
	}
	return false;
}

static std::string
hx_region_consolidate (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	auto args_opt = root.get_child_optional ("params.arguments");
	if (!args_opt) {
		return jsonrpc_error (id, -32602, "Missing arguments for region_consolidate.");
	}
	const pt::ptree& args = *args_opt;
	std::string track_id = args.get<std::string> ("track_id", args.get<std::string> ("trackId", ""));
	if (track_id.empty ()) {
		return jsonrpc_error (id, -32602, "track_id is required for region_consolidate.");
	}
	std::string mode = args.get<std::string> ("mode", "render");
	if (mode != "render" && mode != "combine") {
		return jsonrpc_error (id, -32602, "mode must be 'render' or 'combine'.");
	}
	std::string name = args.get<std::string> ("name", "");

	samplepos_t start_sample = 0;
	samplepos_t end_sample   = 0;
	if (!hx_parse_consolidate_pos (args, "start", start_sample) || !hx_parse_consolidate_pos (args, "end", end_sample)) {
		return jsonrpc_error (id, -32602, "start and end are required, in samples or as bars from bar 1 (start_bar/end_bar or start_bbt/end_bbt).");
	}
	if (start_sample < 0 || end_sample <= start_sample) {
		return jsonrpc_error (id, -32602, "end must be greater than start and start must be non-negative.");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 60000, [sess, id, track_id, mode, name, start_sample, end_sample] () -> std::string {
		std::shared_ptr<ARDOUR::Route> route = sess->route_by_id (PBD::ID (track_id));
		std::shared_ptr<ARDOUR::Track> track = std::dynamic_pointer_cast<ARDOUR::Track> (route);
		if (!track) {
			return jsonrpc_error (id, -32602, "Track not found: " + track_id);
		}
		if (sess->actively_recording () && track->rec_enable_control () && track->rec_enable_control ()->get_value () > 0.5) {
			return jsonrpc_error (id, -32602, "Cannot consolidate while the track is recording.");
		}
		std::shared_ptr<ARDOUR::Playlist> pl = track->playlist ();
		if (!pl) {
			return jsonrpc_error (id, -32602, "Track has no active playlist.");
		}

		std::shared_ptr<ARDOUR::RegionList> in_range = pl->regions_touched (Temporal::timepos_t (start_sample), Temporal::timepos_t (end_sample));
		if (!in_range || in_range->empty ()) {
			return jsonrpc_error (id, -32602, "No regions found in the requested range.");
		}
		for (auto const& r : *in_range) {
			if (r && r->locked ()) {
				return jsonrpc_error (id, -32602, "Cannot consolidate a range containing a locked region.");
			}
		}

		const bool is_midi = (track->data_type () == ARDOUR::DataType::MIDI);
		const bool use_combine = (mode == "combine" && !is_midi);

		sess->begin_reversible_command ("consolidate");
		pl->clear_changes ();
		pl->clear_owned_changes ();

		std::shared_ptr<ARDOUR::Region> result_region;
		if (use_combine) {
			result_region = pl->combine (*in_range, track);
			if (!result_region) {
				sess->abort_reversible_command ();
				return jsonrpc_error (id, -32603, "Failed to combine regions in range.");
			}
		} else {
			ARDOUR::InterThreadInfo itt;
			itt.cancel = false;
			itt.done = false;
			itt.progress = 0.0f;
			std::string bounce_name = name.empty () ? (track->name () + " Consolidated") : name;
			std::shared_ptr<ARDOUR::Region> bounced = track->bounce_range (start_sample, end_sample, itt, std::shared_ptr<ARDOUR::Processor> (), false, bounce_name, false);
			if (!bounced) {
				sess->abort_reversible_command ();
				return jsonrpc_error (id, -32603, "Failed to render consolidated region.");
			}
			pl->freeze ();
			std::list<ARDOUR::TimelineRange> ranges;
			ranges.push_back (ARDOUR::TimelineRange (Temporal::timepos_t (start_sample), Temporal::timepos_t (end_sample), 0));
			/* The pieces the cut leaves outside the range (new regions, or touched ones trimmed in place)
			 * were continuous audio: no fade at the cut edge. Untouched neighbours keep theirs. */
			std::shared_ptr<ARDOUR::RegionList> const before_list = pl->region_list ();
			std::map<std::shared_ptr<ARDOUR::Region>, std::pair<samplepos_t, samplepos_t> > before_cut;
			for (auto const& r : *before_list) {
				before_cut[r] = std::make_pair (r->position_sample (), r->position_sample () + r->length_samples ());
			}
			pl->cut (ranges);
			std::shared_ptr<ARDOUR::RegionList> const after_list = pl->region_list ();
			for (auto const& r : *after_list) {
				auto ar = std::dynamic_pointer_cast<ARDOUR::AudioRegion> (r);
				if (!ar) {
					continue;
				}
				auto const       was     = before_cut.find (r);
				const bool       is_new  = (was == before_cut.end ());
				samplepos_t const pos    = ar->position_sample ();
				samplepos_t const r_end  = pos + ar->length_samples ();
				/* Playlist::cut trims the piece before the range one sample short (Region::modify_end_unchecked):
				 * give that sample back. */
				if ((r_end == start_sample || r_end + 1 == start_sample) && (is_new || was->second.second > start_sample)) {
					if (r_end != start_sample) {
						ar->set_length (Temporal::timecnt_t (start_sample - pos));
					}
					ar->set_fade_out_active (false);
				}
				if (pos == end_sample && (is_new || was->second.first < end_sample)) {
					ar->set_fade_in_active (false);
				}
			}
			PBD::PropertyList plist;
			plist.add (ARDOUR::Properties::whole_file, false);
			if (!is_midi) {
				plist.add (ARDOUR::Properties::fade_in_active, false);
				plist.add (ARDOUR::Properties::fade_out_active, false);
			}
			result_region = ARDOUR::RegionFactory::create (bounced, plist);
			if (is_midi) {
				if (auto mr = std::dynamic_pointer_cast<ARDOUR::MidiRegion> (result_region)) {
					if (auto ms = mr->midi_source (0)) {
						PBD::RWLock::WriterLock lm (ms->mutex ());
						ms->load_model (lm, true);
					}
					if (auto dst_model = mr->model (); dst_model && dst_model->notes ().empty ()) {
						const Temporal::Beats range_start_b = Temporal::TempoMap::use ()->quarters_at (Temporal::timepos_t (start_sample));
						const Temporal::Beats range_end_b   = Temporal::TempoMap::use ()->quarters_at (Temporal::timepos_t (end_sample));
						ARDOUR::MidiModel::NoteDiffCommand* cmd = dst_model->new_note_diff_command ("consolidate notes");
						for (auto const& r : *in_range) {
							auto smr = std::dynamic_pointer_cast<ARDOUR::MidiRegion> (r);
							if (!smr || !smr->model () || smr->muted ()) {
								continue;
							}
							const Temporal::Beats r_pos_b = Temporal::TempoMap::use ()->quarters_at (smr->position ());
							const Temporal::Beats r_end_b = Temporal::TempoMap::use ()->quarters_at (smr->end_position ());
							const Temporal::Beats r_off_b = smr->start ().beats ();
							const Temporal::Beats lim_b   = std::min (range_end_b, r_end_b);
							for (auto const& n : smr->model ()->notes ()) {
								if (n->time () < r_off_b) {
									continue; /* trimmed off the region's start: not heard */
								}
								const Temporal::Beats abs_t = r_pos_b + (n->time () - r_off_b);
								if (abs_t >= range_start_b && abs_t < lim_b) {
									const Temporal::Beats rel_t = abs_t - range_start_b;
									Temporal::Beats       len   = n->length ();
									if (abs_t + len > lim_b) {
										len = lim_b - abs_t;
									}
									if (len > Temporal::Beats ()) {
										cmd->add (std::make_shared<Evoral::Note<Temporal::Beats> > (n->channel (), rel_t, len, n->note (), n->velocity ()));
									}
								}
							}
						}
						dst_model->apply_diff_command_only (cmd);
					}
				}
			}
			pl->add_region (result_region, Temporal::timepos_t (start_sample));
			pl->thaw ();
		}

		sess->add_command (new PBD::StatefulDiffCommand (pl));
		std::vector<PBD::Command*> cmds;
		pl->rdiff (cmds);
		sess->add_commands (cmds);
		sess->commit_reversible_command ();

		std::ostringstream os;
		os << "{\"ok\":true,\"regionId\":\"" << result_region->id ().to_s () << "\""
		   << ",\"name\":\"" << json_escape (result_region->name ()) << "\""
		   << ",\"mode\":\"" << (use_combine ? "combine" : "render") << "\""
		   << ",\"start\":" << result_region->position_sample ()
		   << ",\"length\":" << result_region->length_samples ()
		   << ",\"replacedCount\":" << in_range->size ()
		   << ",\"undoable\":true}";
		return hx_result (id, "Consolidated " + std::to_string (in_range->size ()) + " region(s) into one.", os.str ());
	});
}

static std::string
hx_region_unconsolidate (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	auto args_opt = root.get_child_optional ("params.arguments");
	if (!args_opt) {
		return jsonrpc_error (id, -32602, "Missing arguments for region_unconsolidate.");
	}
	std::string region_id = args_opt->get<std::string> ("region_id", args_opt->get<std::string> ("regionId", ""));
	if (region_id.empty ()) {
		return jsonrpc_error (id, -32602, "region_id is required for region_unconsolidate.");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, id, region_id] () -> std::string {
		std::shared_ptr<ARDOUR::Region> region = ARDOUR::RegionFactory::region_by_id (PBD::ID (region_id));
		if (!region) {
			return jsonrpc_error (id, -32602, "Region not found: " + region_id);
		}
		if (region->data_type () == ARDOUR::DataType::MIDI) {
			return jsonrpc_error (id, -32602, "Cannot unconsolidate a MIDI region.");
		}
		if (region->sources ().empty () || !std::dynamic_pointer_cast<ARDOUR::PlaylistSource> (region->source (0))) {
			return jsonrpc_error (id, -32602, "Region is not a compound region and cannot be unconsolidated.");
		}
		std::shared_ptr<ARDOUR::Playlist> pl = region->playlist ();
		if (!pl) {
			return jsonrpc_error (id, -32602, "Region is not on a playlist.");
		}
		sess->begin_reversible_command ("unconsolidate");
		pl->clear_changes ();
		pl->clear_owned_changes ();
		pl->uncombine (region);
		sess->add_command (new PBD::StatefulDiffCommand (pl));
		std::vector<PBD::Command*> cmds;
		pl->rdiff (cmds);
		sess->add_commands (cmds);
		sess->commit_reversible_command ();
		return hx_result (id, "Unconsolidated compound region.", "{\"ok\":true,\"regionId\":\"" + region_id + "\",\"undoable\":true}");
	});
}

static bool
dispatch_hx_consolidate_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "region/consolidate") {
		response = hx_guarded (id, [&] () { return hx_region_consolidate (session, loop, root, id); });
	} else if (tool_name == "region/unconsolidate") {
		response = hx_guarded (id, [&] () { return hx_region_unconsolidate (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix Consolidate ---- */

/* ==== Hypnomix Virtual Keyboard (r22-eng-virtual-keys): midi_virtual_note, midi_virtual_panic, midi_virtual_route ==== */
static std::mutex g_hx_vkbd_mu;
static std::vector<std::pair<uint16_t, void*> > g_hx_vkbd_active; /* (channel<<8 | note, owning connection) */
static void*                                    g_hx_vkbd_conn = 0; /* connection of the call being served (service thread only) */
static std::string g_hx_vkbd_route_target = "armed";
static std::vector<std::string> g_hx_vkbd_made; /* track inputs the "armed" route connected (dropped when disarmed) */

/* true when a new connection was made */
static bool
hx_vkbd_connect_targets (ARDOUR::Session& session, const std::string& target)
{
	bool made  = false;
	auto vport = session.vkbd_output_port ();
	if (!vport) {
		return false;
	}
	bool held;
	{
		std::lock_guard<std::mutex> lk (g_hx_vkbd_mu);
		held = !g_hx_vkbd_active.empty ();
	}
	auto routes = session.get_routes ();
	if (!routes) {
		return false;
	}
	for (auto const& r : *routes) {
		auto mt = std::dynamic_pointer_cast<ARDOUR::MidiTrack> (r);
		if (!mt || !mt->input ()) {
			continue;
		}
		auto in_port = mt->input ()->midi (0);
		if (!in_port) {
			continue;
		}
		bool want = (target == "armed") ? mt->rec_enable_control ()->get_value () > 0.5 : (mt->id ().to_s () == target);
		const std::string pn = in_port->name ();
		bool connected = vport->connected_to (pn);
		if (want && !connected) {
			vport->connect (pn);
			made = true;
			if (target == "armed") {
				std::lock_guard<std::mutex> lk (g_hx_vkbd_mu);
				if (std::find (g_hx_vkbd_made.begin (), g_hx_vkbd_made.end (), pn) == g_hx_vkbd_made.end ()) {
					g_hx_vkbd_made.push_back (pn);
				}
			}
		} else if (!want && connected) {
			/* "armed": drop only connections it made itself, and not while a note is held (it would hang) */
			bool drop = (target != "armed");
			{
				std::lock_guard<std::mutex> lk (g_hx_vkbd_mu);
				auto it = std::find (g_hx_vkbd_made.begin (), g_hx_vkbd_made.end (), pn);
				if (it != g_hx_vkbd_made.end () && (drop || !held)) {
					drop = true;
					g_hx_vkbd_made.erase (it);
				}
			}
			if (drop) {
				vport->disconnect (pn);
			}
		}
	}
	return made;
}

/* owner == 0: everything (the panic tool); else only the notes a closed connection left on */
static void
hx_vkbd_send_panic (ARDOUR::Session& session, void* owner = 0)
{
	std::vector<uint16_t> release;
	{
		std::lock_guard<std::mutex> lk (g_hx_vkbd_mu);
		for (auto i = g_hx_vkbd_active.begin (); i != g_hx_vkbd_active.end ();) {
			if (!owner || i->second == owner) {
				release.push_back (i->first);
				i = g_hx_vkbd_active.erase (i);
			} else {
				++i;
			}
		}
	}
	if (owner && release.empty ()) {
		return; /* every connection close lands here, the last ones while the server shuts down */
	}
	auto vport = session.vkbd_output_port ();
	if (!vport) {
		return;
	}
	for (uint16_t key : release) {
		MIDI::byte buf[3] = { (MIDI::byte) (0x80 | ((key >> 8) & 0x0F)), (MIDI::byte) (key & 0x7F), 0 };
		vport->write (buf, 3, 0);
	}
	if (!owner) {
		for (int ch = 0; ch < 16; ++ch) {
			MIDI::byte cc123[3] = { (MIDI::byte) (0xB0 | ch), 123, 0 };
			vport->write (cc123, 3, 0);
		}
	}
}

static std::string
hx_midi_virtual_note (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	auto args_opt = root.get_child_optional ("params.arguments");
	if (!args_opt) {
		return jsonrpc_error (id, -32602, "Missing arguments for midi_virtual_note.");
	}
	const pt::ptree& args = *args_opt;
	auto note_opt = args.get_optional<int> ("note");
	auto on_opt = args.get_optional<bool> ("on");
	if (!note_opt || !on_opt) {
		return jsonrpc_error (id, -32602, "note (0-127) and on (true/false) are required.");
	}
	int note = *note_opt;
	bool on = *on_opt;
	int vel = args.get<int> ("velocity", 100);
	int ch = args.get<int> ("channel", 1);

	if (note < 0 || note > 127) {
		return jsonrpc_error (id, -32602, "note must be between 0 and 127.");
	}
	if (on && (vel < 1 || vel > 127)) {
		return jsonrpc_error (id, -32602, "velocity must be between 1 and 127.");
	}
	if (!on && (vel < 0 || vel > 127)) {
		return jsonrpc_error (id, -32602, "velocity must be between 0 and 127.");
	}
	if (ch < 1 || ch > 16) {
		return jsonrpc_error (id, -32602, "channel must be between 1 and 16.");
	}

	auto vport = session.vkbd_output_port ();
	if (!vport) {
		return jsonrpc_error (id, -32603, "Virtual keyboard MIDI port is not available.");
	}

	std::string target;
	{
		std::lock_guard<std::mutex> lk (g_hx_vkbd_mu);
		target = g_hx_vkbd_route_target;
	}
	if (on && hx_vkbd_connect_targets (session, target)) {
		/* a connection made now takes effect a process cycle or two later: do not lose this note to it */
		std::this_thread::sleep_for (std::chrono::milliseconds (100));
	}

	MIDI::byte buf[3] = {
		(MIDI::byte) ((on ? 0x90 : 0x80) | ((ch - 1) & 0x0F)),
		(MIDI::byte) (note & 0x7F),
		(MIDI::byte) (on ? (vel & 0x7F) : 0)
	};
	vport->write (buf, 3, 0);

	uint16_t key = (uint16_t) (((ch - 1) << 8) | (note & 0x7F));
	{
		std::lock_guard<std::mutex> lk (g_hx_vkbd_mu);
		auto it = std::find_if (g_hx_vkbd_active.begin (), g_hx_vkbd_active.end (),
		                        [key] (std::pair<uint16_t, void*> const& a) { return a.first == key; });
		if (on) {
			if (it == g_hx_vkbd_active.end ()) {
				g_hx_vkbd_active.push_back (std::make_pair (key, g_hx_vkbd_conn));
			} else {
				it->second = g_hx_vkbd_conn;
			}
		} else if (it != g_hx_vkbd_active.end ()) {
			g_hx_vkbd_active.erase (it);
		}
	}

	std::ostringstream os;
	os << "{\"ok\":true,\"note\":" << note << ",\"velocity\":" << (on ? vel : 0)
	   << ",\"on\":" << (on ? "true" : "false") << ",\"channel\":" << ch << "}";
	return hx_result (id, on ? "Virtual note on sent." : "Virtual note off sent.", os.str ());
}

static std::string
hx_midi_virtual_panic (ARDOUR::Session& session, const std::string& id)
{
	hx_vkbd_send_panic (session);
	return hx_result (id, "All virtual keyboard notes turned off.", "{\"ok\":true}");
}

static std::string
hx_midi_virtual_route (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	auto args_opt = root.get_child_optional ("params.arguments");
	std::string target = args_opt ? args_opt->get<std::string> ("track_id", args_opt->get<std::string> ("target", "armed")) : "armed";
	if (target.empty ()) {
		return jsonrpc_error (id, -32602, "target must be 'armed' or a MIDI track id.");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, target, id] () -> std::string {
		if (target != "armed") {
			auto r = sess->route_by_id (PBD::ID (target));
			if (!std::dynamic_pointer_cast<ARDOUR::MidiTrack> (r)) {
				return jsonrpc_error (id, -32602, "MIDI track not found: " + target);
			}
		}
		{
			std::lock_guard<std::mutex> lk (g_hx_vkbd_mu);
			g_hx_vkbd_route_target = target;
		}
		hx_vkbd_connect_targets (*sess, target);
		return hx_result (id, "Virtual keyboard routed to " + target, "{\"ok\":true,\"target\":\"" + json_escape (target) + "\"}");
	});
}

static bool
dispatch_hx_vkbd_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "midi_virtual/note") {
		response = hx_guarded (id, [&] () { return hx_midi_virtual_note (session, root, id); });
	} else if (tool_name == "midi_virtual/panic") {
		response = hx_guarded (id, [&] () { return hx_midi_virtual_panic (session, id); });
	} else if (tool_name == "midi_virtual/route") {
		response = hx_guarded (id, [&] () { return hx_midi_virtual_route (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix Virtual Keyboard ---- */


/* natural (nullopt = silence for dB kinds) -> internal, range-checked */
static bool
hx_auto_internal (const HxAuto& a, std::optional<double> n, double& out, std::string& err)
{
	const ARDOUR::ParameterDescriptor& d = a.ctl->desc ();
	if (hx_auto_db_kind (a.kind)) {
		if (!n || *n <= -192.0) {
			if (d.lower > 0) {
				err = string_compose ("this control has no silence: its bottom is %1 dB", hx_auto_num (accurate_coefficient_to_dB (d.lower), 2));
				return false;
			}
			out = 0.0;
			return true;
		}
		out = dB_to_coefficient (*n);
		if (out > d.upper * (1.0 + 1e-6)) {
			err = string_compose ("%1 dB is above this control's top, %2 dB", hx_auto_num (*n, 2), hx_auto_num (accurate_coefficient_to_dB (d.upper), 2));
			return false;
		}
		if (d.lower > 0 && out < d.lower * (1.0 - 1e-6)) {
			err = string_compose ("%1 dB is below this control's bottom, %2 dB", hx_auto_num (*n, 2), hx_auto_num (accurate_coefficient_to_dB (d.lower), 2));
			return false;
		}
		out = std::min ((double)d.upper, std::max ((double)d.lower, out));
		return true;
	}
	if (!n) {
		err = "a value is missing";
		return false;
	}
	if (a.kind == "pan_azimuth") {
		if (*n < -1.0 - 1e-9 || *n > 1.0 + 1e-9) {
			err = "pan values go from -1 (left) to 1 (right)";
			return false;
		}
		out = std::min (1.0, std::max (0.0, (*n + 1.0) / 2.0));
		return true;
	}
	if (a.kind == "mute" || d.toggled) {
		if (*n != 0.0 && *n != 1.0) {
			err = "this control is a switch: values are 0 or 1";
			return false;
		}
		out = *n == 0.0 ? d.lower : d.upper;
		return true;
	}
	const double lo = std::min (d.lower, d.upper), hi = std::max (d.lower, d.upper);
	const double eps = (hi - lo) * 1e-6;
	if (*n < lo - eps || *n > hi + eps) {
		err = string_compose ("%1 is outside this control's range %2 .. %3", hx_auto_num (*n, 4), hx_auto_num (lo, 4), hx_auto_num (hi, 4));
		return false;
	}
	out = std::min (hi, std::max (lo, *n));
	return true;
}

static double
hx_sc_seconds (Temporal::superclock_t sc)
{
	return (double)sc / (double)Temporal::superclock_ticks_per_second ();
}

static Temporal::superclock_t
hx_seconds_sc (double s)
{
	return (Temporal::superclock_t)llround (s * (double)Temporal::superclock_ticks_per_second ());
}

typedef std::vector<std::pair<Temporal::superclock_t, double>> HxAutoEvents;

static HxAutoEvents
hx_auto_events (const std::shared_ptr<ARDOUR::AutomationList>& l)
{
	HxAutoEvents ev;
	for (Evoral::ControlList::const_iterator i = l->begin (); i != l->end (); ++i) {
		ev.push_back (std::make_pair ((*i)->when.superclocks (), (*i)->value));
	}
	return ev;
}

static double
hx_auto_interp (Evoral::ControlList::InterpolationStyle st, double a, double b, double f, double lower, double upper)
{
	switch (st) {
		case Evoral::ControlList::Discrete:
			return a;
		case Evoral::ControlList::Logarithmic:
			return interpolate_logarithmic (a, b, f, lower, upper);
		case Evoral::ControlList::Exponential:
			return interpolate_gain (a, b, f, upper);
		default:
			return interpolate_linear (a, b, f);
	}
}

struct HxAutoSlope {
	bool   any  = false;
	bool   jump = false; /* a step: two values at one time, or a discrete list */
	double rate = 0;     /* natural units per second, steepest */
	double t0 = 0, t1 = 0, v0 = 0, v1 = 0;
};

/* the steepest slope (natural units per second, as the list plays it) of the segments that touch [lo, hi] */
static HxAutoSlope
hx_auto_steepest (const HxAuto& a, const HxAutoEvents& ev, Temporal::superclock_t lo, Temporal::superclock_t hi)
{
	HxAutoSlope                                   s;
	const Evoral::ControlList::InterpolationStyle st = a.ctl->alist ()->interpolation ();
	const double                                  lower = a.ctl->desc ().lower, upper = a.ctl->desc ().upper;
	for (size_t i = 1; i < ev.size (); ++i) {
		const Temporal::superclock_t t0 = ev[i - 1].first, t1 = ev[i].first;
		if (t1 < lo || t0 > hi) {
			continue;
		}
		const double n0 = hx_auto_natural_floored (a, ev[i - 1].second), n1 = hx_auto_natural_floored (a, ev[i].second);
		bool         jump = false;
		double       rate = 0;
		if (std::fabs (n1 - n0) < 1e-9) {
			rate = 0;
		} else if (t1 <= t0 || st == Evoral::ControlList::Discrete) {
			jump = true;
		} else {
			const int    K  = 32;
			const double dt = hx_sc_seconds (t1 - t0) / K;
			double       prev = n0;
			for (int k = 1; k <= K; ++k) {
				const double v = hx_auto_natural_floored (a, hx_auto_interp (st, ev[i - 1].second, ev[i].second, (double)k / K, lower, upper));
				rate           = std::max (rate, std::fabs (v - prev) / dt);
				prev           = v;
			}
		}
		if (!s.any || (jump && !s.jump) || (jump == s.jump && rate > s.rate)) {
			s.any  = true;
			s.jump = jump;
			s.rate = rate;
			s.t0 = hx_sc_seconds (t0), s.t1 = hx_sc_seconds (t1), s.v0 = n0, s.v1 = n1;
		}
	}
	return s;
}

static std::string
hx_auto_slope_json (const HxAuto& a, const HxAutoSlope& s)
{
	if (!s.any) {
		return "null";
	}
	std::ostringstream ss;
	ss << "{\"perSecond\":" << (s.jump ? "null" : hx_auto_num (s.rate, 3)) << ",\"jump\":" << (s.jump ? "true" : "false")
	   << ",\"unit\":\"" << (hx_auto_db_kind (a.kind) ? "dB/s" : "units/s") << "\",\"from\":{\"time\":" << hx_auto_num (s.t0)
	   << ",\"value\":" << hx_auto_num (s.v0, 3) << "},\"to\":{\"time\":" << hx_auto_num (s.t1) << ",\"value\":" << hx_auto_num (s.v1, 3) << "}}";
	return ss.str ();
}

static std::string
hx_auto_route_json (ARDOUR::Session& s, const std::shared_ptr<ARDOUR::Route>& r)
{
	std::ostringstream ss;
	const bool         bus = !r->is_track () && !r->is_master () && !r->is_monitor ();
	ss << "\"trackId\":\"" << json_escape (r->id ().to_s ()) << "\",\"trackName\":\"" << json_escape (r->name ()) << "\""
	   << ",\"routeType\":\"" << route_type_string (r) << "\",\"isBus\":" << (bus ? "true" : "false")
	   << ",\"isMaster\":" << (r->is_master () ? "true" : "false");

	/* the group this route belongs to, and the group whose bus it is */
	std::shared_ptr<ARDOUR::RouteGroup> mg = r->route_group ();
	if (mg) {
		std::shared_ptr<ARDOUR::Route> gb = mg->subgroup_bus ().lock ();
		ss << ",\"memberOf\":{\"groupId\":\"" << json_escape (mg->id ().to_s ()) << "\",\"name\":\"" << json_escape (mg->name ()) << "\",\"busId\":"
		   << (gb ? "\"" + json_escape (gb->id ().to_s ()) + "\"" : std::string ("null")) << "}";
	} else {
		ss << ",\"memberOf\":null";
	}
	std::shared_ptr<ARDOUR::RouteGroup> of;
	for (auto const& g : s.route_groups ()) {
		if (g->subgroup_bus ().lock () == r) {
			of = g;
		}
	}
	if (of) {
		ss << ",\"busOfGroup\":{\"groupId\":\"" << json_escape (of->id ().to_s ()) << "\",\"name\":\"" << json_escape (of->name ()) << "\",\"members\":[";
		bool first = true;
		for (auto const& m : *of->route_list ()) {
			ss << (first ? "" : ",") << "{\"trackId\":\"" << json_escape (m->id ().to_s ()) << "\",\"name\":\"" << json_escape (m->name ())
			   << "\",\"routeType\":\"" << route_type_string (m) << "\"}";
			first = false;
		}
		ss << "]}";
	} else {
		ss << ",\"busOfGroup\":null";
	}

	/* every route that feeds this one directly: its output wired to our input, an internal (aux) send to us, or an
	 * external send (any processor with its own output ports) wired to our input. Every send counts, switched off
	 * too: a switched-off send keeps its port connections, and switching it on would carry that track here. Only
	 * our own input counts: a send wired to a plug-in's sidechain input feeds a key, not what this route carries
	 * (so not Route::direct_feeds_according_to_reality, which counts sidechain inputs as inputs) */
	ss << ",\"feeders\":[";
	bool                                 first  = true;
	std::shared_ptr<ARDOUR::RouteList const> routes = s.get_routes ();
	std::shared_ptr<const ARDOUR::IO>    in     = r->input ();
	for (auto const& o : *routes) {
		if (o == r || o->is_monitor ()) {
			continue;
		}
		const bool wired = o->output ()->connected_to (in);
		bool       send  = (bool)o->internal_send_for (r);
		if (!wired && !send) {
			std::shared_ptr<ARDOUR::IO> main_out = o->output ();
			o->foreach_processor ([&] (std::weak_ptr<ARDOUR::Processor> wp) {
				if (send) {
					return;
				}
				std::shared_ptr<ARDOUR::IOProcessor> iop = std::dynamic_pointer_cast<ARDOUR::IOProcessor> (wp.lock ());
				if (!iop || std::dynamic_pointer_cast<ARDOUR::InternalSend> (iop)) {
					return;
				}
				std::shared_ptr<ARDOUR::IO> out = iop->output ();
				if (out && out != main_out && out->connected_to (in)) {
					send = true;
				}
			});
		}
		if (!wired && !send) {
			continue;
		}
		ss << (first ? "" : ",") << "{\"trackId\":\"" << json_escape (o->id ().to_s ()) << "\",\"name\":\"" << json_escape (o->name ())
		   << "\",\"routeType\":\"" << route_type_string (o) << "\",\"via\":\"" << (wired ? "output" : "send") << "\"}";
		first = false;
	}
	ss << "]";
	return ss.str ();
}

static std::string
hx_auto_control_json (const HxAuto& a)
{
	std::shared_ptr<ARDOUR::AutomationList> l = a.ctl->alist ();
	const ARDOUR::ParameterDescriptor&      d = a.ctl->desc ();
	std::ostringstream                      ss;
	ss << "{\"control\":\"" << json_escape (a.control) << "\",\"kind\":\"" << a.kind << "\",\"name\":\"" << json_escape (a.name) << "\""
	   << ",\"unit\":\"" << hx_auto_unit (a) << "\",\"state\":\"" << hx_auto_state_name (l->automation_state ()) << "\""
	   << ",\"points\":" << l->size () << ",\"interpolation\":\"" << hx_auto_interp_name (l->interpolation ()) << "\""
	   << ",\"toggled\":" << ((a.kind == "mute" || d.toggled) ? "true" : "false")
	   << ",\"min\":" << hx_auto_natural_json (a, std::min (d.lower, d.upper)) << ",\"max\":" << hx_auto_natural_json (a, std::max (d.lower, d.upper))
	   << ",\"normal\":" << hx_auto_natural_json (a, d.normal) << ",\"current\":" << hx_auto_natural_json (a, a.ctl->get_value ());
	if (a.kind == "send") {
		ss << ",\"processorId\":\"" << json_escape (a.processor_id) << "\",\"sendIndex\":" << a.send_index << ",\"sendName\":\"" << json_escape (a.processor_name) << "\"";
		if (!a.target_id.empty ()) {
			ss << ",\"targetId\":\"" << json_escape (a.target_id) << "\",\"targetName\":\"" << json_escape (a.target_name) << "\"";
		}
	} else if (a.kind == "plugin") {
		ss << ",\"processorId\":\"" << json_escape (a.processor_id) << "\",\"pluginIndex\":" << a.plugin_index << ",\"pluginName\":\""
		   << json_escape (a.processor_name) << "\",\"parameterIndex\":" << a.param_index << ",\"controlId\":" << a.control_id
		   << ",\"parameterName\":\"" << json_escape (d.label) << "\"";
	}
	ss << "}";
	return ss.str ();
}

static std::shared_ptr<ARDOUR::Route>
hx_auto_route (ARDOUR::Session& s, const pt::ptree& root, std::string& err)
{
	const std::string rid = hx_arg_string (root, { "track_id" }).value_or ("");
	if (rid.empty ()) {
		err = "Missing track_id (a route id from tracks_list)";
		return std::shared_ptr<ARDOUR::Route> ();
	}
	std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (s, rid);
	if (!r) {
		err = "Track not found (track_id must be a route id from tracks_list)";
	}
	return r;
}

/* optional start / end seconds; false (and err) when invalid */
static bool
hx_auto_range_args (const pt::ptree& root, std::optional<double>& start, std::optional<double>& end, std::string& err)
{
	if (!hx_arg_number (root, { "start" }, start) || !hx_arg_number (root, { "end" }, end)) {
		err = "start and end are seconds (numbers)";
		return false;
	}
	if ((start && *start < 0) || (end && *end < 0)) {
		err = "start and end must be 0 or more seconds";
		return false;
	}
	if (start && end && *end < *start) {
		err = "end must not be before start";
		return false;
	}
	return true;
}

static std::string
hx_auto_points_json (const HxAuto& a, const HxAutoEvents& ev, Temporal::superclock_t lo, Temporal::superclock_t hi, size_t& n)
{
	std::ostringstream ss;
	ss << "[";
	n = 0;
	for (auto const& e : ev) {
		if (e.first < lo || e.first > hi) {
			continue;
		}
		ss << (n ? "," : "") << "{\"time\":" << hx_auto_num (hx_sc_seconds (e.first)) << ",\"value\":" << hx_auto_natural_json (a, e.second) << "}";
		++n;
	}
	ss << "]";
	return ss.str ();
}

static std::string
hx_auto_list (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "only_automated" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const bool       only = hx_arg_bool (root, { "only_automated" }, false);
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, root, id, only] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Route> r = hx_auto_route (*sess, root, err);
		if (!r) {
			return jsonrpc_error (id, -32602, err);
		}
		std::ostringstream ss;
		ss << "{" << hx_auto_route_json (*sess, r) << ",\"controls\":[";
		size_t n = 0, automated = 0;
		for (auto const& a : hx_auto_controls (r)) {
			const bool has = a.ctl->alist ()->size () > 0 || a.ctl->alist ()->automation_state () != ARDOUR::Off;
			automated += has ? 1 : 0;
			if (only && !has) {
				continue;
			}
			ss << (n ? "," : "") << hx_auto_control_json (a);
			++n;
		}
		ss << "]}";
		return hx_result (id, string_compose ("%1 automatable controls on %2, %3 with automation", n, r->name (), automated), ss.str ());
	});
}

static std::string
hx_auto_get (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad, err;
	if (hx2_unknown_args (root, { "track_id", "control", "start", "end" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::optional<double> start, end;
	if (!hx_auto_range_args (root, start, end, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	const std::string control = hx_arg_string (root, { "control" }).value_or ("");
	if (control.empty ()) {
		return jsonrpc_error (id, -32602, "Missing control (gain, trim, pan_azimuth, pan_width, mute, send:<id>, plugin:<id>:<parameter>)");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, root, id, control, start, end] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Route> r = hx_auto_route (*sess, root, err);
		HxAuto                         a;
		if (!r || !hx_auto_find (r, control, a, err)) {
			return jsonrpc_error (id, -32602, err);
		}
		const HxAutoEvents           ev = hx_auto_events (a.ctl->alist ());
		const Temporal::superclock_t lo = start ? hx_seconds_sc (*start) : std::numeric_limits<Temporal::superclock_t>::min ();
		const Temporal::superclock_t hi = end ? hx_seconds_sc (*end) : std::numeric_limits<Temporal::superclock_t>::max ();
		size_t                       n  = 0;
		const std::string            pts = hx_auto_points_json (a, ev, lo, hi, n);
		const HxAutoSlope            sl  = hx_auto_steepest (a, ev, lo, hi);
		std::string                  st  = hx_auto_control_json (a);
		st.insert (st.size () - 1, std::string (",\"trackId\":\"") + json_escape (r->id ().to_s ()) + "\",\"trackName\":\"" + json_escape (r->name ()) +
		                               "\",\"start\":" + (start ? hx_auto_num (*start) : "null") + ",\"end\":" + (end ? hx_auto_num (*end) : "null") +
		                               ",\"returned\":" + std::to_string (n) + ",\"steepest\":" + hx_auto_slope_json (a, sl) + ",\"pointList\":" + pts);
		return hx_result (id, string_compose ("%1 points (%2)", n, hx_auto_state_name (a.ctl->alist ()->automation_state ())), st);
	});
}

/* points: [{time, value}] or [[time, value]]; value null (or "-inf") is silence on dB controls */
static bool
hx_auto_parse_points (const pt::ptree& root, std::vector<std::pair<double, std::optional<double>>>& out, std::string& err)
{
	const pt::ptree* pn = hx_arg_node (root, { "points" });
	if (!pn || (pn->empty () && !pn->data ().empty ())) {
		err = "Missing points: [{\"time\": seconds, \"value\": v}, ...] (dB for gain, trim and sends)";
		return false;
	}
	auto num = [] (const pt::ptree& n, std::optional<double>& v, bool& ok) {
		ok = true;
		v  = std::nullopt;
		if (!n.empty ()) {
			ok = false;
			return;
		}
		const std::string& s = n.data ();
		if (s == "null" || s == "-inf" || s == "-Infinity") {
			return;
		}
		if (s == "true" || s == "false") {
			v = s == "true" ? 1.0 : 0.0;
			return;
		}
		char*        end = 0;
		const double d   = std::strtod (s.c_str (), &end);
		if (s.empty () || !end || *end != '\0' || !std::isfinite (d)) {
			ok = false;
			return;
		}
		v = d;
	};
	for (auto const& kv : *pn) {
		const pt::ptree&      p = kv.second;
		std::optional<double> t, v;
		bool                  ok1 = false, ok2 = false;
		if (p.find ("time") != p.not_found () || p.find ("value") != p.not_found ()) {
			if (p.find ("time") == p.not_found () || p.find ("value") == p.not_found ()) {
				err = "each point needs time and value";
				return false;
			}
			num (p.find ("time")->second, t, ok1);
			num (p.find ("value")->second, v, ok2);
		} else {
			std::vector<const pt::ptree*> e;
			for (auto const& c : p) {
				e.push_back (&c.second);
			}
			if (e.size () != 2) {
				err = "each point is {\"time\": s, \"value\": v} or [s, v]";
				return false;
			}
			num (*e[0], t, ok1);
			num (*e[1], v, ok2);
		}
		if (!ok1 || !ok2 || !t) {
			err = "point times are seconds and values are numbers (null for silence on dB controls)";
			return false;
		}
		if (*t < 0) {
			err = "point times must be 0 or more seconds";
			return false;
		}
		out.push_back (std::make_pair (*t, v));
	}
	if (out.size () > 20000) {
		err = "at most 20000 points per call";
		return false;
	}
	std::stable_sort (out.begin (), out.end (), [] (auto const& x, auto const& y) { return x.first < y.first; });
	return true;
}

static std::string
hx_auto_write (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad, err;
	if (hx2_unknown_args (root, { "track_id", "control", "points", "mode", "curve", "state", "start", "end", "guard", "force" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string control = hx_arg_string (root, { "control" }).value_or ("");
	if (control.empty ()) {
		return jsonrpc_error (id, -32602, "Missing control (gain, trim, pan_azimuth, pan_width, mute, send:<id>, plugin:<id>:<parameter>)");
	}
	std::string mode = hx_arg_string (root, { "mode" }).value_or ("replace-range");
	std::replace (mode.begin (), mode.end (), '_', '-');
	if (mode != "replace-range" && mode != "replace-all") {
		return jsonrpc_error (id, -32602, "mode must be replace-range or replace-all");
	}
	std::string curve = hx_arg_string (root, { "curve" }).value_or ("linear");
	std::replace (curve.begin (), curve.end (), '-', '_');
	if (curve != "linear" && curve != "s_curve") {
		return jsonrpc_error (id, -32602, "curve must be linear or s_curve");
	}
	const std::string state_s = hx_arg_string (root, { "state" }).value_or ("play");
	ARDOUR::AutoState state   = ARDOUR::Play;
	if (state_s != "keep" && !hx_auto_state_from_name (state_s, state)) {
		return jsonrpc_error (id, -32602, "state must be play, manual, touch, latch, write or keep");
	}
	std::optional<double> start, end;
	if (!hx_auto_range_args (root, start, end, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	if (mode == "replace-all" && (start || end)) {
		return jsonrpc_error (id, -32602, "start and end go with mode replace-range");
	}
	std::vector<std::pair<double, std::optional<double>>> pts;
	if (!hx_auto_parse_points (root, pts, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	if (pts.empty () && mode == "replace-range" && !(start && end)) {
		return jsonrpc_error (id, -32602, "No points: give points, or start and end to empty a range (automation_clear does the same)");
	}
	if (mode == "replace-range") {
		for (auto const& p : pts) {
			if ((start && p.first < *start - 1e-9) || (end && p.first > *end + 1e-9)) {
				return jsonrpc_error (id, -32602, string_compose ("the point at %1 s is outside start .. end", hx_auto_num (p.first, 3)));
			}
		}
	}
	const bool guard = hx_arg_bool (root, { "guard" }, true);
	const bool force = hx_arg_bool (root, { "force" }, false);

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [=] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Route> r = hx_auto_route (*sess, root, err);
		HxAuto                         a;
		if (!r || !hx_auto_find (r, control, a, err)) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::AutomationList> l       = a.ctl->alist ();
		const bool                              toggled = a.kind == "mute" || a.ctl->desc ().toggled;
		if (curve == "s_curve" && toggled) {
			return jsonrpc_error (id, -32602, "s_curve needs a continuous control: this one is a switch (use curve linear)");
		}

		/* the new points, in internal values, with the S-curve points in between */
		HxAutoEvents nw;
		for (size_t i = 0; i < pts.size (); ++i) {
			double v;
			if (!hx_auto_internal (a, pts[i].second, v, err)) {
				return jsonrpc_error (id, -32602, string_compose ("point %1 (%2 s): %3", i + 1, hx_auto_num (pts[i].first, 3), err));
			}
			const Temporal::superclock_t t = hx_seconds_sc (pts[i].first);
			if (curve == "s_curve" && !nw.empty ()) {
				const Temporal::superclock_t t0 = nw.back ().first;
				const double                 n0 = hx_auto_natural_floored (a, nw.back ().second), n1 = hx_auto_natural_floored (a, v);
				const double                 dur = hx_sc_seconds (t - t0);
				if (dur > 0 && std::fabs (n1 - n0) > 1e-9) {
					const int N = std::max (8, std::min (64, (int)std::ceil (dur / 0.05)));
					for (int k = 1; k < N; ++k) {
						const double f  = (1.0 - std::cos (M_PI * (double)k / N)) / 2.0;
						const double nk = n0 + (n1 - n0) * f;
						double       vk;
						std::string  e2;
						if (!hx_auto_internal (a, (hx_auto_db_kind (a.kind) && nk <= hx_auto_floor_db) ? std::optional<double> () : std::optional<double> (nk), vk, e2)) {
							vk = v;
						}
						nw.push_back (std::make_pair (t0 + (Temporal::superclock_t)llround ((double)(t - t0) * k / N), vk));
					}
				}
			}
			nw.push_back (std::make_pair (t, v));
		}

		/* the whole new list */
		const HxAutoEvents     old = hx_auto_events (l);
		HxAutoEvents           fin;
		Temporal::superclock_t lo = 0, hi = std::numeric_limits<Temporal::superclock_t>::max ();
		int                    guards = 0;
		size_t                 removed = 0;
		if (mode == "replace-all") {
			fin     = nw;
			removed = old.size ();
		} else {
			lo = start ? hx_seconds_sc (*start) : nw.front ().first;
			hi = end ? hx_seconds_sc (*end) : nw.back ().first;
			const double gs = old.empty () ? a.ctl->get_value () : l->eval (Temporal::timepos_t::from_superclock (lo));
			const double ge = old.empty () ? a.ctl->get_value () : l->eval (Temporal::timepos_t::from_superclock (hi));
			for (auto const& e : old) {
				if (e.first < lo) {
					fin.push_back (e);
				}
			}
			if (guard && (nw.empty () || nw.front ().first != lo)) {
				fin.push_back (std::make_pair (lo, gs));
				++guards;
			}
			fin.insert (fin.end (), nw.begin (), nw.end ());
			if (guard && (nw.empty () || nw.back ().first != hi) && hi != lo) {
				fin.push_back (std::make_pair (hi, ge));
				++guards;
			}
			for (auto const& e : old) {
				if (e.first > hi) {
					fin.push_back (e);
				} else if (e.first >= lo) {
					++removed;
				}
			}
		}

		/* the slope check covers every segment that touches what was written */
		const Temporal::superclock_t clo = fin.empty () ? 0 : (mode == "replace-all" ? fin.front ().first : lo);
		const Temporal::superclock_t chi = fin.empty () ? 0 : (mode == "replace-all" ? fin.back ().first : hi);
		const HxAutoSlope            sl  = hx_auto_steepest (a, fin, clo, chi);
		const bool                   dbk = hx_auto_db_kind (a.kind);
		if (dbk && sl.any && (sl.jump || sl.rate > hx_auto_max_db_per_s) && !force) {
			const double change = std::fabs (sl.v1 - sl.v0);
			if (sl.jump) {
				return jsonrpc_error (id, -32602, string_compose ("Refused: the move at %1 s jumps from %2 dB to %3 dB at once; gain moves must stay under %4 dB/s (spread it over at least %5 s, or pass force:true)",
				                                                  hx_auto_num (sl.t1, 3), hx_auto_num (sl.v0, 1), hx_auto_num (sl.v1, 1), hx_auto_num (hx_auto_max_db_per_s, 0), hx_auto_num (change / hx_auto_max_db_per_s, 2)));
			}
			return jsonrpc_error (id, -32602, string_compose ("Refused: the move from %1 s (%2 dB) to %3 s (%4 dB) reaches %5 dB/s, steeper than %6 dB/s (spread it over at least %7 s, or pass force:true)",
			                                                  hx_auto_num (sl.t0, 3), hx_auto_num (sl.v0, 1), hx_auto_num (sl.t1, 3), hx_auto_num (sl.v1, 1), hx_auto_num (sl.rate, 1), hx_auto_num (hx_auto_max_db_per_s, 0),
			                                                  hx_auto_num ((sl.t1 - sl.t0) * sl.rate / hx_auto_max_db_per_s, 2)));
		}

		const ARDOUR::AutoState prev = l->automation_state ();
		XMLNode&                before = l->get_state ();
		l->freeze ();
		l->clear ();
		for (auto const& e : fin) {
			l->fast_simple_add (Temporal::timepos_t::from_superclock (e.first), e.second);
		}
		l->thaw ();
		if (state_s != "keep") {
			a.ctl->set_automation_state (state);
		}
		XMLNode& after = l->get_state ();
		sess->begin_reversible_command ("write automation");
		sess->add_command (new MementoCommand<ARDOUR::AutomationList> (*l.get (), &before, &after));
		sess->commit_reversible_command ();
		sess->set_dirty ();

		std::string st = hx_auto_control_json (a);
		st.insert (st.size () - 1, std::string (",\"trackId\":\"") + json_escape (r->id ().to_s ()) + "\",\"trackName\":\"" + json_escape (r->name ()) + "\",\"mode\":\"" + mode +
		                               "\",\"curve\":\"" + curve + "\",\"written\":" + std::to_string (nw.size ()) + ",\"given\":" + std::to_string (pts.size ()) +
		                               ",\"guards\":" + std::to_string (guards) + ",\"removed\":" + std::to_string (removed) + ",\"previousState\":\"" + hx_auto_state_name (prev) +
		                               "\",\"steepest\":" + hx_auto_slope_json (a, sl) + ",\"forced\":" + ((force && dbk && sl.any && (sl.jump || sl.rate > hx_auto_max_db_per_s)) ? "true" : "false") +
		                               ",\"undoable\":true");
		std::string text = string_compose ("Automation written on %1 %2: %3 points (%4)", r->name (), a.name, l->size (), hx_auto_state_name (l->automation_state ()));
		if (dbk && sl.any && !sl.jump) {
			text += string_compose ("; steepest move %1 dB/s", hx_auto_num (sl.rate, 2));
		}
		return hx_result (id, text, st);
	});
}

static std::string
hx_auto_clear (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad, err;
	if (hx2_unknown_args (root, { "track_id", "control", "start", "end" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::optional<double> start, end;
	if (!hx_auto_range_args (root, start, end, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	if ((bool)start != (bool)end) {
		return jsonrpc_error (id, -32602, "give both start and end to clear a range, or neither to clear it all");
	}
	const std::string control = hx_arg_string (root, { "control" }).value_or ("");
	if (control.empty ()) {
		return jsonrpc_error (id, -32602, "Missing control (gain, trim, pan_azimuth, pan_width, mute, send:<id>, plugin:<id>:<parameter>)");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [=] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Route> r = hx_auto_route (*sess, root, err);
		HxAuto                         a;
		if (!r || !hx_auto_find (r, control, a, err)) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::AutomationList> l   = a.ctl->alist ();
		const HxAutoEvents                      old = hx_auto_events (l);
		HxAutoEvents                            fin;
		const Temporal::superclock_t            lo = start ? hx_seconds_sc (*start) : 0, hi = end ? hx_seconds_sc (*end) : 0;
		for (auto const& e : old) {
			if (start && (e.first < lo || e.first > hi)) {
				fin.push_back (e);
			}
		}
		const size_t removed = old.size () - fin.size ();
		if (removed > 0) {
			XMLNode& before = l->get_state ();
			l->freeze ();
			l->clear ();
			for (auto const& e : fin) {
				l->fast_simple_add (Temporal::timepos_t::from_superclock (e.first), e.second);
			}
			l->thaw ();
			XMLNode& after = l->get_state ();
			sess->begin_reversible_command ("clear automation");
			sess->add_command (new MementoCommand<ARDOUR::AutomationList> (*l.get (), &before, &after));
			sess->commit_reversible_command ();
			sess->set_dirty ();
		}
		std::string st = hx_auto_control_json (a);
		st.insert (st.size () - 1, std::string (",\"trackId\":\"") + json_escape (r->id ().to_s ()) + "\",\"removed\":" + std::to_string (removed) +
		                               ",\"undoable\":" + (removed ? "true" : "false"));
		return hx_result (id, removed ? string_compose ("Removed %1 points (the state stays %2)", removed, hx_auto_state_name (l->automation_state ())) : std::string ("Nothing to remove"), st);
	});
}

static std::string
hx_auto_set_state (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "control", "state" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string control = hx_arg_string (root, { "control" }).value_or ("");
	if (control.empty ()) {
		return jsonrpc_error (id, -32602, "Missing control");
	}
	ARDOUR::AutoState state;
	if (!hx_auto_state_from_name (hx_arg_string (root, { "state" }).value_or (""), state)) {
		return jsonrpc_error (id, -32602, "state must be manual, play, write, touch or latch");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [=] () -> std::string {
		std::string                    err;
		std::shared_ptr<ARDOUR::Route> r = hx_auto_route (*sess, root, err);
		HxAuto                         a;
		if (!r || !hx_auto_find (r, control, a, err)) {
			return jsonrpc_error (id, -32602, err);
		}
		const ARDOUR::AutoState prev = a.ctl->alist ()->automation_state ();
		a.ctl->set_automation_state (state);
		if (prev != state) {
			sess->set_dirty ();
		}
		std::string st = hx_auto_control_json (a);
		st.insert (st.size () - 1, std::string (",\"trackId\":\"") + json_escape (r->id ().to_s ()) + "\",\"previous\":\"" + hx_auto_state_name (prev) + "\",\"undoable\":false");
		return hx_result (id, string_compose ("%1 %2: %3 (was %4; not an undo step: set it back with this tool)", r->name (), a.name, hx_auto_state_name (state), hx_auto_state_name (prev)), st);
	});
}

static bool
dispatch_hx_auto_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "automation/list") {
		response = hx_guarded (id, [&] () { return hx_auto_list (session, loop, root, id); });
	} else if (tool_name == "automation/get") {
		response = hx_guarded (id, [&] () { return hx_auto_get (session, loop, root, id); });
	} else if (tool_name == "automation/write") {
		response = hx_guarded (id, [&] () { return hx_auto_write (session, loop, root, id); });
	} else if (tool_name == "automation/clear") {
		response = hx_guarded (id, [&] () { return hx_auto_clear (session, loop, root, id); });
	} else if (tool_name == "automation/set_state") {
		response = hx_guarded (id, [&] () { return hx_auto_set_state (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix automation ---- */

/* ==== Hypnomix tempo map (LIVE_GAPS #15): tempo_get_map, tempo_set_points, tempo_set_meter. One block with its own
 * dispatcher (dispatch_hx_tempo_tool_call). Each change is one undo step: the TempoMap write_copy / update (or
 * abort_update) pattern with a Temporal::TempoCommand holding the map before and after, as the editor does. ==== */

static std::string
hx_bbt_json (Temporal::BBT_Time const& b)
{
	std::ostringstream ss;
	ss << "{\"bar\":" << b.bars << ",\"beat\":" << b.beats << ",\"ticks\":" << b.ticks << "}";
	return ss.str ();
}

static double
hx_beats_double (Temporal::Beats const& b)
{
	return (double)b.get_beats () + (double)b.get_ticks () / (double)Temporal::ticks_per_beat;
}

static std::string
hx_tempo_map_json (ARDOUR::Session& s, Temporal::TempoMap::SharedPtr const& tm)
{
	const int          sr = std::max (1, (int)s.sample_rate ());
	std::ostringstream ss;
	ss << "{\"tempos\":[";
	bool first = true;
	for (Temporal::TempoPoint const& t : tm->tempos ()) {
		const bool marker = dynamic_cast<Temporal::MusicTimePoint const*> (&t) != 0;
		ss << (first ? "" : ",") << "{\"time\":" << hx_auto_num (hx_sc_seconds (t.sclock ())) << ",\"sample\":" << Temporal::superclock_to_samples (t.sclock (), sr)
		   << ",\"bbt\":" << hx_bbt_json (t.bbt ()) << ",\"quarters\":" << hx_auto_num (hx_beats_double (t.beats ()), 4)
		   << ",\"bpm\":" << hx_auto_num (t.note_types_per_minute (), 4) << ",\"bpmEnd\":" << hx_auto_num (t.end_note_types_per_minute (), 4)
		   << ",\"ramped\":" << (t.ramped () ? "true" : "false") << ",\"noteType\":" << t.note_type ()
		   << ",\"quarterBpm\":" << hx_auto_num (t.quarter_notes_per_minute (), 4) << ",\"continuing\":" << (t.continuing () ? "true" : "false")
		   << ",\"bbtMarker\":" << (marker ? "true" : "false") << "}";
		first = false;
	}
	ss << "],\"meters\":[";
	first = true;
	for (Temporal::MeterPoint const& m : tm->meters ()) {
		ss << (first ? "" : ",") << "{\"time\":" << hx_auto_num (hx_sc_seconds (m.sclock ())) << ",\"bbt\":" << hx_bbt_json (m.bbt ())
		   << ",\"divisionsPerBar\":" << m.divisions_per_bar () << ",\"noteValue\":" << m.note_value () << "}";
		first = false;
	}
	ss << "],\"bbtMarkers\":[";
	first = true;
	for (Temporal::MusicTimePoint const& b : tm->bartimes ()) {
		ss << (first ? "" : ",") << "{\"time\":" << hx_auto_num (hx_sc_seconds (b.sclock ())) << ",\"bbt\":" << hx_bbt_json (b.bbt ())
		   << ",\"name\":\"" << json_escape (b.name ()) << "\",\"bpm\":" << hx_auto_num (b.note_types_per_minute (), 4) << "}";
		first = false;
	}
	ss << "]}";
	return ss.str ();
}

static std::string
hx_tempo_get_map (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, {}, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, id] () -> std::string {
		Temporal::TempoMap::SharedPtr tm = Temporal::TempoMap::fetch ();
		return hx_result (id, string_compose ("%1 tempo points, %2 meters, %3 BBT markers", tm->tempos ().size (), tm->meters ().size (), tm->bartimes ().size ()),
		                  hx_tempo_map_json (*sess, tm));
	});
}

struct HxTempoIn {
	bool   by_bar = false;
	int    bar = 1, beat = 1;
	double time     = 0;
	double bpm      = 120;
	double bpm_end  = 120;
	int    note_type = 4;
};

/* drops the writable copy (and its lock) unless committed */
struct HxTempoEdit {
	Temporal::TempoMap::WritableSharedPtr map;
	XMLNode*                              before = 0;
	bool                                  done   = false;
	HxTempoEdit () : map (Temporal::TempoMap::write_copy ()) { before = &map->get_state (); }
	~HxTempoEdit ()
	{
		if (!done) {
			delete before;
			Temporal::TempoMap::abort_update ();
			Temporal::TempoMap::fetch ();
		}
	}
	void commit (ARDOUR::Session& s, const std::string& what)
	{
		Temporal::TempoMap::update (map);
		done            = true;
		XMLNode& after = map->get_state ();
		s.begin_reversible_command (what);
		s.add_command (new Temporal::TempoCommand (what, before, &after));
		s.commit_reversible_command ();
		s.set_dirty ();
		Temporal::TempoMap::fetch ();
	}
};

static bool
hx_tempo_parse_points (const pt::ptree& root, std::vector<HxTempoIn>& out, std::string& err)
{
	const pt::ptree* pn = hx_arg_node (root, { "points" });
	if (!pn || (pn->empty () && !pn->data ().empty ())) {
		err = "Missing points: [{\"bar\": 1, \"beat\": 1, \"bpm\": 120}, {\"time\": 30.0, \"bpm\": 118, \"bpm_end\": 112}, ...]";
		return false;
	}
	for (auto const& kv : *pn) {
		const pt::ptree& p = kv.second;
		HxTempoIn        in;
		auto             num = [&p] (const char* k, std::optional<double>& v) -> bool {
                        v = std::nullopt;
                        pt::ptree::const_assoc_iterator it = p.find (k);
                        if (it == p.not_found ()) {
                                return true;
                        }
                        char*              end = 0;
                        const std::string& s   = it->second.data ();
                        const double       d   = std::strtod (s.c_str (), &end);
                        if (!it->second.empty () || s.empty () || !end || *end != '\0' || !std::isfinite (d)) {
                                return false;
                        }
                        v = d;
                        return true;
		};
		for (auto const& c : p) {
			if (c.first != "bar" && c.first != "beat" && c.first != "time" && c.first != "bpm" && c.first != "bpm_end" && c.first != "note_type") {
				err = "Unknown point field: " + c.first + " (bar, beat, time, bpm, bpm_end, note_type)";
				return false;
			}
		}
		std::optional<double> bar, beat, time, bpm, bpm_end, nt;
		if (!num ("bar", bar) || !num ("beat", beat) || !num ("time", time) || !num ("bpm", bpm) || !num ("bpm_end", bpm_end) || !num ("note_type", nt)) {
			err = "point fields are numbers";
			return false;
		}
		if ((bool)bar == (bool)time) {
			err = "each point needs bar (and beat) or time (seconds), not both";
			return false;
		}
		if (beat && !bar) {
			err = "beat goes with bar";
			return false;
		}
		if (bar) {
			if (*bar < 1 || *bar != std::floor (*bar) || *bar > 100000) {
				err = "bar is a whole number from 1";
				return false;
			}
			if (beat && (*beat < 1 || *beat != std::floor (*beat) || *beat > 64)) {
				err = "beat is a whole number from 1 (tempo changes sit on a beat)";
				return false;
			}
			in.by_bar = true;
			in.bar    = (int)*bar;
			in.beat   = beat ? (int)*beat : 1;
		} else {
			if (*time < 0 || *time > 86400) {
				err = "time is seconds from the session start";
				return false;
			}
			in.time = *time;
		}
		if (!bpm) {
			err = "each point needs bpm";
			return false;
		}
		in.bpm     = *bpm;
		in.bpm_end = bpm_end ? *bpm_end : *bpm;
		if (in.bpm < 20 || in.bpm > 400 || in.bpm_end < 20 || in.bpm_end > 400) {
			err = string_compose ("tempo must be 20 to 400 BPM (got %1)", hx_auto_num ((in.bpm < 20 || in.bpm > 400) ? in.bpm : in.bpm_end, 2));
			return false;
		}
		if (nt) {
			const int n = (int)*nt;
			if (n != *nt || (n != 1 && n != 2 && n != 4 && n != 8 && n != 16)) {
				err = "note_type is 1, 2, 4, 8 or 16 (the note the BPM counts; 4 = quarter notes)";
				return false;
			}
			in.note_type = n;
		}
		out.push_back (in);
	}
	if (out.size () > 4096) {
		err = "at most 4096 tempo points per call";
		return false;
	}
	return true;
}

static std::string
hx_tempo_set_points (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad, err;
	if (hx2_unknown_args (root, { "points", "mode", "start", "end", "start_bar", "end_bar" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::string mode = hx_arg_string (root, { "mode" }).value_or ("replace-range");
	std::replace (mode.begin (), mode.end (), '_', '-');
	if (mode != "replace-range" && mode != "replace-all") {
		return jsonrpc_error (id, -32602, "mode must be replace-range or replace-all");
	}
	std::vector<HxTempoIn> pts;
	if (!hx_tempo_parse_points (root, pts, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	std::optional<double> start, end, sbar, ebar;
	if (!hx_auto_range_args (root, start, end, err) || !hx_arg_number (root, { "start_bar" }, sbar) || !hx_arg_number (root, { "end_bar" }, ebar)) {
		return jsonrpc_error (id, -32602, err.empty () ? std::string ("start_bar and end_bar are whole bar numbers") : err);
	}
	if ((start && sbar) || (end && ebar)) {
		return jsonrpc_error (id, -32602, "give the range in seconds (start, end) or in bars (start_bar, end_bar), not both");
	}
	if ((sbar && (*sbar < 1 || *sbar != std::floor (*sbar))) || (ebar && (*ebar < 1 || *ebar != std::floor (*ebar))) || (sbar && ebar && *ebar < *sbar)) {
		return jsonrpc_error (id, -32602, "start_bar and end_bar are whole bar numbers from 1, end_bar not before start_bar");
	}
	if (mode == "replace-all" && (start || end || sbar || ebar)) {
		return jsonrpc_error (id, -32602, "a range goes with mode replace-range");
	}
	if (pts.empty () && (mode == "replace-all" || !((start || sbar) && (end || ebar)))) {
		return jsonrpc_error (id, -32602, "No points: replace-all needs at least the starting tempo; an empty replace-range needs start and end");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [=] () -> std::string {
		HxTempoEdit                           ed;
		Temporal::TempoMap::WritableSharedPtr m = ed.map;

		/* every position as a beat on the map as it is now (a tempo point keeps its bar and beat when earlier tempos change) */
		std::vector<Temporal::Beats> at;
		for (auto const& p : pts) {
			Temporal::Beats q;
			if (p.by_bar) {
				q = m->quarters_at (Temporal::BBT_Argument (p.bar, p.beat, 0));
			} else {
				q = m->quarters_at (Temporal::timepos_t::from_superclock (hx_seconds_sc (p.time)));
				q = m->metric_at (q, false).round_to_beat (q);
			}
			at.push_back (q);
		}
		std::vector<size_t> order (pts.size ());
		for (size_t i = 0; i < order.size (); ++i) {
			order[i] = i;
		}
		std::stable_sort (order.begin (), order.end (), [&at] (size_t x, size_t y) { return at[x] < at[y]; });
		for (size_t i = 1; i < order.size (); ++i) {
			if (at[order[i]] == at[order[i - 1]]) {
				const Temporal::BBT_Argument b = m->bbt_at (at[order[i]]);
				return jsonrpc_error (id, -32602, string_compose ("two points land on the same beat (bar %1 beat %2)", b.bars, b.beats));
			}
		}
		if (mode == "replace-all" && (order.empty () || at[order[0]] != Temporal::Beats ())) {
			return jsonrpc_error (id, -32602, "replace-all needs a point at bar 1 beat 1 (time 0): the tempo the session starts with");
		}

		Temporal::Beats lo, hi;
		if (mode == "replace-all") {
			hi = Temporal::Beats (std::numeric_limits<int32_t>::max () / 4, 0);
		} else {
			if (sbar) {
				lo = m->quarters_at (Temporal::BBT_Argument ((int)*sbar, 1, 0));
			} else if (start) {
				lo = m->quarters_at (Temporal::timepos_t::from_superclock (hx_seconds_sc (*start)));
			} else {
				lo = at[order.front ()];
			}
			if (ebar) {
				hi = m->quarters_at (Temporal::BBT_Argument ((int)*ebar, 1, 0));
			} else if (end) {
				hi = m->quarters_at (Temporal::timepos_t::from_superclock (hx_seconds_sc (*end)));
			} else {
				hi = at[order.back ()];
			}
			for (size_t i : order) {
				if (at[i] < lo || at[i] > hi) {
					const Temporal::BBT_Argument b = m->bbt_at (at[i]);
					return jsonrpc_error (id, -32602, string_compose ("the point at bar %1 beat %2 is outside the range", b.bars, b.beats));
				}
			}
		}

		/* take out the tempo points in the range (the first one and BBT markers stay; the first is overwritten by a point at the start) */
		std::vector<Temporal::TempoPoint const*> rm;
		size_t                                   kept_markers = 0;
		for (Temporal::TempoPoint const& t : m->tempos ()) {
			if (t.beats () < lo || t.beats () > hi || t.sclock () == 0) {
				continue;
			}
			if (dynamic_cast<Temporal::MusicTimePoint const*> (&t)) {
				++kept_markers;
				continue;
			}
			rm.push_back (&t);
		}
		for (auto const* t : rm) {
			m->remove_tempo (*t, false);
		}
		for (size_t i : order) {
			m->set_tempo (Temporal::Tempo (pts[i].bpm, pts[i].bpm_end, (int8_t)pts[i].note_type), Temporal::timepos_t (at[i]));
		}
		/* recompute the whole map (positions and ramps) from the start */
		const Temporal::Tempo t0 (m->tempos ().front ());
		m->change_tempo (const_cast<Temporal::TempoPoint&> (m->tempos ().front ()), t0);

		if (m->tempos ().back ().ramped ()) {
			const Temporal::BBT_Time b = m->tempos ().back ().bbt ();
			return jsonrpc_error (id, -32602, string_compose ("the last tempo point (bar %1 beat %2) ramps, but no later tempo point ends the ramp: add one, or give it no bpm_end", b.bars, b.beats));
		}

		ed.commit (*sess, "set tempo map");
		Temporal::TempoMap::SharedPtr tm = Temporal::TempoMap::fetch ();
		std::string                   st = hx_tempo_map_json (*sess, tm);
		st.insert (st.size () - 1, std::string (",\"mode\":\"") + mode + "\",\"set\":" + std::to_string (pts.size ()) + ",\"removed\":" + std::to_string (rm.size ()) +
		                               ",\"keptBbtMarkers\":" + std::to_string (kept_markers) + ",\"undoable\":true");
		return hx_result (id, string_compose ("Tempo map set: %1 points (%2 removed); one undo step", tm->tempos ().size (), rm.size ()), st);
	});
}

static std::string
hx_tempo_set_meter (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "bar", "divisions_per_bar", "note_value", "remove" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::optional<double> bar, dpb, nv;
	if (!hx_arg_number (root, { "bar" }, bar) || !hx_arg_number (root, { "divisions_per_bar" }, dpb) || !hx_arg_number (root, { "note_value" }, nv)) {
		return jsonrpc_error (id, -32602, "bar, divisions_per_bar and note_value are numbers");
	}
	const bool remove = hx_arg_bool (root, { "remove" }, false);
	if (!bar || *bar < 1 || *bar != std::floor (*bar) || *bar > 100000) {
		return jsonrpc_error (id, -32602, "bar is a whole number from 1 (meter changes sit on a bar line)");
	}
	if (!remove) {
		if (!dpb || *dpb < 1 || *dpb > 32 || *dpb != std::floor (*dpb)) {
			return jsonrpc_error (id, -32602, "divisions_per_bar is a whole number from 1 to 32");
		}
		const int n = nv ? (int)*nv : 4;
		if ((nv && n != *nv) || (n != 1 && n != 2 && n != 4 && n != 8 && n != 16 && n != 32)) {
			return jsonrpc_error (id, -32602, "note_value is 1, 2, 4, 8, 16 or 32");
		}
	} else if (dpb || nv) {
		return jsonrpc_error (id, -32602, "remove takes only bar");
	}
	const int        b    = (int)*bar;
	const int        d    = dpb ? (int)*dpb : 4;
	const int        n    = nv ? (int)*nv : 4;
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [=] () -> std::string {
		HxTempoEdit                           ed;
		Temporal::TempoMap::WritableSharedPtr m = ed.map;
		if (remove) {
			Temporal::MeterPoint const* found = 0;
			for (Temporal::MeterPoint const& mp : m->meters ()) {
				if (mp.bbt ().bars == b && mp.bbt ().beats == 1 && !dynamic_cast<Temporal::MusicTimePoint const*> (&mp)) {
					found = &mp;
				}
			}
			if (!found) {
				return jsonrpc_error (id, -32602, string_compose ("no meter change at bar %1", b));
			}
			if (m->is_initial (*found)) {
				return jsonrpc_error (id, -32602, "the first meter cannot be removed: set it instead");
			}
			m->remove_meter (*found);
		} else {
			m->set_meter (Temporal::Meter ((int8_t)d, (int8_t)n), Temporal::BBT_Argument (b, 1, 0));
		}
		ed.commit (*sess, remove ? "remove meter" : "set meter");
		Temporal::TempoMap::SharedPtr tm = Temporal::TempoMap::fetch ();
		std::string                   st = hx_tempo_map_json (*sess, tm);
		st.insert (st.size () - 1, ",\"undoable\":true");
		return hx_result (id, remove ? string_compose ("Meter change at bar %1 removed; one undo step", b) : string_compose ("Meter %1/%2 from bar %3; one undo step", d, n, b), st);
	});
}

static bool
dispatch_hx_tempo_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "tempo/get_map") {
		response = hx_guarded (id, [&] () { return hx_tempo_get_map (session, loop, root, id); });
	} else if (tool_name == "tempo/set_points") {
		response = hx_guarded (id, [&] () { return hx_tempo_set_points (session, loop, root, id); });
	} else if (tool_name == "tempo/set_meter") {
		response = hx_guarded (id, [&] () { return hx_tempo_set_meter (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix tempo map ---- */

/* ==== Hypnomix MIDI note preview: midi_note_preview. One block with its own dispatcher
 * (dispatch_hx_midi_preview_tool_call). Sends an immediate note-on on the track's instrument and
 * schedules the matching note-off on the UI main loop; no undo step and does not dirty the session. ==== */

static std::string
hx_midi_note_preview (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId", "note", "velocity", "duration_ms", "durationMs", "channel" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}

	const std::optional<std::string> track_id = hx_arg_string (root, { "track_id", "trackId" });
	if (!track_id || track_id->empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}

	const std::optional<int64_t> note_opt = get_optional_std<int64_t> (root, "params.arguments.note");
	if (!note_opt || *note_opt < 0 || *note_opt > 127) {
		return jsonrpc_error (id, -32602, "note must be an integer 0..127");
	}

	const std::optional<int64_t> vel_opt = get_optional_std<int64_t> (root, "params.arguments.velocity");
	if (!vel_opt || *vel_opt < 0 || *vel_opt > 127) {
		return jsonrpc_error (id, -32602, "velocity must be an integer 0..127");
	}

	int64_t duration_ms = 250;
	const std::optional<int64_t> dur_snake = get_optional_std<int64_t> (root, "params.arguments.duration_ms");
	const std::optional<int64_t> dur_camel = get_optional_std<int64_t> (root, "params.arguments.durationMs");
	if (dur_snake) {
		duration_ms = *dur_snake;
	} else if (dur_camel) {
		duration_ms = *dur_camel;
	}
	if (duration_ms < 50 || duration_ms > 2000) {
		return jsonrpc_error (id, -32602, "duration_ms must be an integer 50..2000");
	}

	int64_t channel = 1;
	const std::optional<int64_t> ch_opt = get_optional_std<int64_t> (root, "params.arguments.channel");
	if (ch_opt) {
		channel = *ch_opt;
	}
	if (channel < 1 || channel > 16) {
		return jsonrpc_error (id, -32602, "channel must be an integer 1..16");
	}

	ARDOUR::Session* sess    = &session;
	const std::string tid    = *track_id;
	const uint8_t     n_val  = (uint8_t)*note_opt;
	const uint8_t     v_val  = (uint8_t)*vel_opt;
	const uint8_t     ch_idx = (uint8_t)(channel - 1);
	const unsigned int dur   = (unsigned int)duration_ms;

	return hx_run_on_ui (loop, id, 5000, [sess, id, tid, n_val, v_val, ch_idx, channel, dur] () -> std::string {
		std::shared_ptr<ARDOUR::Route>     route = route_by_mcp_id (*sess, tid);
		std::shared_ptr<ARDOUR::MidiTrack> mt    = std::dynamic_pointer_cast<ARDOUR::MidiTrack> (route);
		if (!mt) {
			return jsonrpc_error (id, -32602, "track_id not found or not a MIDI track");
		}

		uint8_t on_ev[3] = { (uint8_t)(0x90 | ch_idx), n_val, v_val };
		mt->write_immediate_event (Evoral::MIDI_EVENT, 3, on_ev);

		std::weak_ptr<ARDOUR::MidiTrack> weak_mt (mt);
		const uint8_t off_status = (uint8_t)(0x80 | ch_idx);
		Glib::signal_timeout ().connect_once ([weak_mt, off_status, n_val] () {
			std::shared_ptr<ARDOUR::MidiTrack> t = weak_mt.lock ();
			if (!t) {
				return;
			}
			uint8_t off_ev[3] = { off_status, n_val, 0 };
			t->write_immediate_event (Evoral::MIDI_EVENT, 3, off_ev);
		}, dur);

		std::ostringstream st;
		st << "{\"ok\":true"
		   << ",\"trackId\":\"" << json_escape (tid) << "\""
		   << ",\"note\":" << (int)n_val
		   << ",\"velocity\":" << (int)v_val
		   << ",\"channel\":" << channel
		   << ",\"durationMs\":" << dur
		   << "}";
		return hx_result (id, "MIDI note previewed", st.str ());
	});
}

static bool
dispatch_hx_midi_preview_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "midi_note/preview") {
		response = hx_guarded (id, [&] () { return hx_midi_note_preview (session, loop, root, id); });
		return true;
	}
	return false;
}

/* ---- end of Hypnomix MIDI note preview ---- */

/* ==== Hypnomix click: transport_set_click, transport_set_count_in. One block with its own dispatcher
 * (dispatch_hx_click_tool_call). Click settings live in RC Config (clicking, click-gain, click-record-only,
 * use-click-emphasis); count-in (count-in, count-in-bars) lives in session config and is saved per session. ==== */

static std::string
hx_click_state_json (ARDOUR::Session& session)
{
	std::string f = hx_click_state_fields_json (session);
	/* hx_click_state_fields_json starts with ',' */
	return "{" + (f.empty () ? std::string () : f.substr (1)) + "}";
}

static bool
hx_click_arg_bool_opt (const pt::ptree& root, const char* key, std::optional<bool>& out)
{
	auto args = root.get_child_optional ("params.arguments");
	if (!args) {
		return true;
	}
	auto it = args->find (key);
	if (it == args->not_found ()) {
		return true;
	}
	const std::string raw = it->second.get_value<std::string> ();
	if (raw == "true") {
		out = true;
		return true;
	}
	if (raw == "false") {
		out = false;
		return true;
	}
	return false;
}

static std::string
hx_transport_set_click (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "enabled", "gain_db", "record_only", "emphasis" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::optional<bool>   enabled, record_only, emphasis;
	std::optional<double> gain_db;
	if (!hx_click_arg_bool_opt (root, "enabled", enabled) ||
	    !hx_click_arg_bool_opt (root, "record_only", record_only) ||
	    !hx_click_arg_bool_opt (root, "emphasis", emphasis)) {
		return jsonrpc_error (id, -32602, "enabled, record_only, and emphasis must be booleans");
	}
	if (!hx_arg_number (root, { "gain_db" }, gain_db)) {
		return jsonrpc_error (id, -32602, "gain_db must be a number");
	}
	if (gain_db && (*gain_db < -40.0 || *gain_db > 6.0)) {
		return jsonrpc_error (id, -32602, "gain_db must be between -40 and +6 dB");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [=] () -> std::string {
		if (enabled) {
			ARDOUR::Config->set_clicking (*enabled);
		}
		if (gain_db) {
			const ARDOUR::gain_t lin = dB_to_coefficient (*gain_db);
			ARDOUR::Config->set_click_gain (lin);
			if (sess->click_gain ()) {
				sess->click_gain ()->gain_control ()->set_value (lin, PBD::Controllable::NoGroup);
			}
		}
		if (record_only) {
			ARDOUR::Config->set_click_record_only (*record_only);
		}
		if (emphasis) {
			ARDOUR::Config->set_use_click_emphasis (*emphasis);
		}
		return hx_result (id, "Metronome click updated", hx_click_state_json (*sess));
	});
}

static std::string
hx_transport_set_count_in (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "bars" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::optional<double> bars_num;
	if (!hx_arg_number (root, { "bars" }, bars_num) || !bars_num) {
		return jsonrpc_error (id, -32602, "bars is required (0, 1, 2, or 4)");
	}
	const int bars = (int)*bars_num;
	if ((double)bars != *bars_num || (bars != 0 && bars != 1 && bars != 2 && bars != 4)) {
		return jsonrpc_error (id, -32602, "bars must be 0, 1, 2, or 4");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [=] () -> std::string {
		sess->config.set_count_in_bars ((uint32_t)bars);
		sess->config.set_count_in (bars > 0);
		return hx_result (id, string_compose ("Count-in set to %1 bar(s)", bars), hx_click_state_json (*sess));
	});
}

static bool
dispatch_hx_click_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "transport/set_click") {
		response = hx_guarded (id, [&] () { return hx_transport_set_click (session, loop, root, id); });
	} else if (tool_name == "transport/set_count_in") {
		response = hx_guarded (id, [&] () { return hx_transport_set_count_in (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix click ---- */

/* ==== Hypnomix plug-in scan: plugin_rescan, plugin_scan_status ====
 * Runs out-of-process plug-in scanning off the GUI/audio threads with a per-plug-in
 * timeout, caches results in the engine's config folder, and reports counts and failures. */

struct HxPluginScanState {
	std::mutex  mu;
	bool        scanning        = false;
	bool        last_ok         = true;
	std::string last_error;
	std::string current_type;
	std::string current_plugin;
	size_t      failed_count    = 0;
	std::string last_failed_json = "[]";
	std::string last_counts_json = "{\"vst3\":0,\"au\":0,\"vst\":0,\"lv2\":0}";
};

static HxPluginScanState&
hx_plugin_scan_state ()
{
	static HxPluginScanState s;
	return s;
}

static bool
hx_plugin_scan_in_progress ()
{
	auto& st = hx_plugin_scan_state ();
	std::lock_guard<std::mutex> lk (st.mu);
	return st.scanning;
}

static std::string
hx_scan_format_token (ARDOUR::PluginType t)
{
	switch (t) {
		case ARDOUR::VST3:
			return "vst3";
		case ARDOUR::AudioUnit:
			return "au";
		case ARDOUR::MacVST:
		case ARDOUR::Windows_VST:
		case ARDOUR::LXVST:
			return "vst";
		case ARDOUR::LV2:
			return "lv2";
		case ARDOUR::LADSPA:
			return "ladspa";
		case ARDOUR::Lua:
			return "lua";
		default:
			return "other";
	}
}

static std::string
hx_scan_error_reason (const std::string& text)
{
	std::istringstream iss (text);
	std::string        line;
	std::string        first_non_header;
	while (std::getline (iss, line)) {
		while (!line.empty () && (line.back () == '\r' || line.back () == ' ' || line.back () == '\t')) {
			line.pop_back ();
		}
		size_t start = 0;
		while (start < line.size () && (line[start] == ' ' || line[start] == '\t')) {
			++start;
		}
		line = line.substr (start);
		if (line.empty ()) {
			continue;
		}
		/* Skip scanner header lines like "VST3 module-path '...'" */
		if (line.rfind ("VST3 module-path", 0) == 0
		    || line.rfind ("VST2 module-path", 0) == 0
		    || line.rfind ("VST module-path", 0) == 0
		    || line.rfind ("Scanning ", 0) == 0) {
			continue;
		}
		if (first_non_header.empty ()) {
			first_non_header = line;
		}
		std::string low = lower_ascii (line);
		if (low.find ("error") != std::string::npos
		    || low.find ("fail") != std::string::npos
		    || low.find ("cannot") != std::string::npos
		    || low.find ("could not") != std::string::npos
		    || low.find ("timeout") != std::string::npos
		    || low.find ("crash") != std::string::npos
		    || low.find ("invalid") != std::string::npos
		    || low.find ("blacklisted") != std::string::npos) {
			if (line.size () > 240) {
				line = line.substr (0, 240);
			}
			return line;
		}
	}
	if (first_non_header.size () > 240) {
		first_non_header = first_non_header.substr (0, 240);
	}
	return first_non_header;
}

static std::string
hx_plugin_scan_counts_json (ARDOUR::PluginManager& manager)
{
	const size_t n_vst3 = manager.vst3_plugin_info ().size ();
	const size_t n_au   = manager.au_plugin_info ().size ();
	const size_t n_vst  = manager.mac_vst_plugin_info ().size ()
	                    + manager.windows_vst_plugin_info ().size ()
	                    + manager.lxvst_plugin_info ().size ();
	const size_t n_lv2  = manager.lv2_plugin_info ().size ();
	std::ostringstream out;
	out << "{\"vst3\":" << n_vst3
	    << ",\"au\":" << n_au
	    << ",\"vst\":" << n_vst
	    << ",\"lv2\":" << n_lv2 << "}";
	return out.str ();
}

static std::string
hx_plugin_scanners_json ()
{
	std::ostringstream out;
	out << "{\"vst3\":" << (!ARDOUR::PluginManager::vst3_scanner_bin_path.empty () ? "true" : "false")
	    << ",\"au\":" << (!ARDOUR::PluginManager::auv2_scanner_bin_path.empty () ? "true" : "false")
	    << ",\"vst\":" << (!ARDOUR::PluginManager::vst2_scanner_bin_path.empty () ? "true" : "false") << "}";
	return out.str ();
}

static std::string
hx_plugin_rescan (const pt::ptree& root, const std::string& id)
{
	bool do_vst3 = false;
	bool do_au   = false;
	bool do_vst  = false;
	bool do_lv2  = false;
	bool any_fmt = false;

	if (auto fmts = root.get_child_optional ("params.arguments.formats")) {
		for (const auto& item : *fmts) {
			const std::string f = lower_ascii (item.second.get_value<std::string> (""));
			if (f == "vst3") {
				do_vst3 = true;
				any_fmt = true;
			} else if (f == "au" || f == "audiounit") {
				do_au   = true;
				any_fmt = true;
			} else if (f == "vst" || f == "vst2" || f == "macvst") {
				do_vst  = true;
				any_fmt = true;
			} else if (f == "lv2") {
				do_lv2  = true;
				any_fmt = true;
			} else {
				return jsonrpc_error (id, -32602, "Unknown plug-in format: " + f);
			}
		}
	}
	if (!any_fmt) {
		do_vst3 = do_au = do_vst = do_lv2 = true;
	}

	const bool force = root.get<bool> ("params.arguments.force", false);

	int timeout_sec = 30;
	if (auto tnode = root.get_child_optional ("params.arguments.timeoutSec")) {
		const std::string raw = tnode->get_value<std::string> ("");
		if (raw.empty () || raw.find_first_not_of ("0123456789") != std::string::npos) {
			return jsonrpc_error (id, -32602, "Invalid timeoutSec: must be a positive integer");
		}
		try {
			long v = std::stol (raw);
			if (v <= 0 || v > 3600) {
				return jsonrpc_error (id, -32602, "Invalid timeoutSec: must be a positive integer");
			}
			timeout_sec = static_cast<int> (v);
		} catch (...) {
			return jsonrpc_error (id, -32602, "Invalid timeoutSec: must be a positive integer");
		}
	}

	auto& st = hx_plugin_scan_state ();
	{
		std::lock_guard<std::mutex> lk (st.mu);
		if (st.scanning) {
			return jsonrpc_error (id, -32000, "Plug-in scan already in progress");
		}
		st.scanning       = true;
		st.last_ok        = true;
		st.last_error.clear ();
		st.current_type.clear ();
		st.current_plugin.clear ();
		st.last_counts_json = hx_plugin_scan_counts_json (ARDOUR::PluginManager::instance ());
	}

	/* Run the scan asynchronously on a detached worker thread that owns all its state. */
	std::thread ([do_lv2, do_vst, do_vst3, do_au, force, timeout_sec] () {
		auto&                  state        = hx_plugin_scan_state ();
		ARDOUR::PluginManager& manager      = ARDOUR::PluginManager::instance ();
		const uint32_t         prev_timeout = ARDOUR::Config->get_plugin_scan_timeout ();
		PBD::ScopedConnection  scan_conn;

		struct ScanGuard {
			HxPluginScanState&     s;
			PBD::ScopedConnection& conn;
			uint32_t               saved_timeout;
			~ScanGuard ()
			{
				conn.disconnect ();
				/* the scan saved the config with the temporary timeout: put the old value back on disk too */
				try {
					if (ARDOUR::Config->set_plugin_scan_timeout (saved_timeout)) {
						ARDOUR::Config->save_state ();
					}
				} catch (...) {
				}
				std::lock_guard<std::mutex> lk (s.mu);
				s.scanning = false;
				s.current_type.clear ();
				s.current_plugin.clear ();
			}
		} guard { state, scan_conn, prev_timeout };

		try {
			ARDOUR::Config->set_plugin_scan_timeout (static_cast<uint32_t> (timeout_sec * 10));

			if (force) {
				if (do_vst3) {
					manager.clear_vst3_cache ();
					manager.clear_vst3_blacklist ();
				}
				if (do_au) {
					manager.clear_au_cache ();
					manager.clear_au_blacklist ();
				}
				if (do_vst) {
					manager.clear_vst_cache ();
					manager.clear_vst_blacklist ();
				}
			}

			ARDOUR::PluginScanMessage.connect_same_thread (scan_conn, [] (std::string type, std::string plugin, bool /*can_cancel*/) {
				auto& s = hx_plugin_scan_state ();
				std::lock_guard<std::mutex> lk (s.mu);
				if (type == "closeme") {
					s.current_type.clear ();
					s.current_plugin.clear ();
				} else {
					s.current_type   = type;
					s.current_plugin = plugin;
				}
			});

			/* scan_timeout=true: refresh_formats resets the cancel state first, which would clear an earlier enable_scan_timeout () */
			const bool refreshed = manager.refresh_formats (false, do_lv2, do_vst, do_vst3, do_au, true);
			if (!refreshed) {
				std::lock_guard<std::mutex> lk (state.mu);
				state.last_ok    = false;
				state.last_error = "Plug-in manager busy";
				return;
			}

			manager.clear_stale_log ();
			std::vector<std::shared_ptr<ARDOUR::PluginScanLogEntry> > log_entries;
			manager.scan_log (log_entries);

			std::ostringstream failed_json;
			failed_json << "[";
			bool   first_failed = true;
			size_t failed_count = 0;

			for (const auto& entry : log_entries) {
				if (!entry) {
					continue;
				}
				const auto r       = entry->result ();
				const bool is_fail = (r & ARDOUR::PluginScanLogEntry::Error)
				                  || (r & ARDOUR::PluginScanLogEntry::TimeOut)
				                  || (r & ARDOUR::PluginScanLogEntry::Incompatible)
				                  || (r & ARDOUR::PluginScanLogEntry::Blacklisted);
				if (!is_fail) {
					continue;
				}
				const std::string fmt = hx_scan_format_token (entry->type ());
				if ((fmt == "vst3" && !do_vst3) || (fmt == "au" && !do_au)
				    || (fmt == "vst" && !do_vst) || (fmt == "lv2" && !do_lv2)) {
					continue;
				}
				/* Skip stale entries whose bundle/file no longer exists on disk. */
				const std::string epath = entry->path ();
				if ((fmt == "vst3" || fmt == "vst" || fmt == "lv2") && !epath.empty ()
				    && !Glib::file_test (epath, Glib::FILE_TEST_EXISTS)) {
					continue;
				}
				std::string status = "error";
				if (r & ARDOUR::PluginScanLogEntry::TimeOut) {
					status = "timeout";
				} else if (r & ARDOUR::PluginScanLogEntry::Incompatible) {
					status = "incompatible";
				} else if (r & ARDOUR::PluginScanLogEntry::Blacklisted) {
					status = "blacklisted";
				}
				std::string reason = hx_scan_error_reason (entry->log ());
				if (reason.empty ()) {
					reason = (status == "timeout") ? "Scan timed out" : "Scan failed";
				}
				if (!first_failed) {
					failed_json << ",";
				}
				first_failed = false;
				++failed_count;
				failed_json << "{\"format\":\"" << json_escape (fmt) << "\""
				            << ",\"path\":\"" << json_escape (epath) << "\""
				            << ",\"status\":\"" << json_escape (status) << "\""
				            << ",\"reason\":\"" << json_escape (reason) << "\"}";
			}
			failed_json << "]";

			const std::string counts_json = hx_plugin_scan_counts_json (manager);
			{
				std::lock_guard<std::mutex> lk (state.mu);
				state.last_ok          = true;
				state.last_error.clear ();
				state.failed_count     = failed_count;
				state.last_failed_json = failed_json.str ();
				state.last_counts_json = counts_json;
			}
		} catch (std::exception const& e) {
			std::lock_guard<std::mutex> lk (state.mu);
			state.last_ok    = false;
			state.last_error = std::string ("Scan error: ") + e.what ();
		} catch (...) {
			std::lock_guard<std::mutex> lk (state.mu);
			state.last_ok    = false;
			state.last_error = "Scan error: unknown exception";
		}
	}).detach ();

	std::ostringstream fmts_out;
	fmts_out << "[";
	bool ff = true;
	auto add_f = [&] (const char* name, bool en) {
		if (!en) {
			return;
		}
		if (!ff) {
			fmts_out << ",";
		}
		ff = false;
		fmts_out << "\"" << name << "\"";
	};
	add_f ("vst3", do_vst3);
	add_f ("au", do_au);
	add_f ("vst", do_vst);
	add_f ("lv2", do_lv2);
	fmts_out << "]";

	std::ostringstream res;
	res << "{\"ok\":true"
	    << ",\"started\":true"
	    << ",\"formats\":" << fmts_out.str ()
	    << ",\"force\":" << (force ? "true" : "false")
	    << ",\"scanners\":" << hx_plugin_scanners_json ()
	    << "}";
	return hx_result (id, "Plug-in scan started", res.str ());
}

static std::string
hx_plugin_scan_status (const std::string& id)
{
	auto& st = hx_plugin_scan_state ();
	bool        scanning;
	bool        last_ok;
	std::string last_error;
	std::string cur_type;
	std::string cur_plugin;
	size_t      failed_count;
	std::string failed_json;
	std::string counts_json;
	{
		std::lock_guard<std::mutex> lk (st.mu);
		scanning     = st.scanning;
		last_ok      = st.last_ok;
		last_error   = st.last_error;
		cur_type     = st.current_type;
		cur_plugin   = st.current_plugin;
		failed_count = st.failed_count;
		failed_json  = st.last_failed_json;
		counts_json  = st.last_counts_json;
	}
	if (!scanning) {
		counts_json = hx_plugin_scan_counts_json (ARDOUR::PluginManager::instance ());
	}
	auto bypassed_list = ARDOUR::PluginManager::instance ().watchdog_bypassed ();
	std::ostringstream bypassed_json;
	bypassed_json << "[";
	for (size_t i = 0; i < bypassed_list.size (); ++i) {
		if (i > 0) {
			bypassed_json << ",";
		}
		bypassed_json << "{\"id\":\"" << json_escape (bypassed_list[i].id) << "\""
		              << ",\"name\":\"" << json_escape (bypassed_list[i].name) << "\""
		              << ",\"elapsedMs\":" << bypassed_list[i].elapsed_ms
		              << ",\"reason\":\"" << json_escape (bypassed_list[i].reason) << "\"}";
	}
	bypassed_json << "]";

	std::ostringstream res;
	res << "{\"scanning\":" << (scanning ? "true" : "false")
	    << ",\"ok\":" << (last_ok ? "true" : "false")
	    << ",\"error\":\"" << json_escape (last_error) << "\""
	    << ",\"currentFormat\":\"" << json_escape (cur_type) << "\""
	    << ",\"currentPlugin\":\"" << json_escape (cur_plugin) << "\""
	    << ",\"counts\":" << counts_json
	    << ",\"failedCount\":" << failed_count
	    << ",\"failed\":" << failed_json
	    << ",\"bypassed\":" << bypassed_json.str ()
	    << ",\"scanners\":" << hx_plugin_scanners_json ()
	    << "}";
	return hx_result (id, "Plug-in scan status", res.str ());
}

static std::string
hx_plugin_blocklist (const pt::ptree& root, const std::string& id)
{
	const std::string action = root.get<std::string> ("params.arguments.action", "list");
	auto&             mgr    = ARDOUR::PluginManager::instance ();

	bool        removed    = false;
	std::string target_id;
	if (action == "remove") {
		target_id = root.get<std::string> ("params.arguments.id", "");
		if (target_id.empty ()) {
			return jsonrpc_error (id, -32602, "Missing id for plugin_blocklist remove");
		}
		removed = mgr.blocklist_remove (target_id);
	} else if (action == "clear_bypassed") {
		target_id = root.get<std::string> ("params.arguments.id", "");
		if (!target_id.empty ()) {
			mgr.clear_watchdog_bypassed_for (target_id);
		} else {
			mgr.clear_watchdog_bypassed ();
		}
	} else if (action != "list") {
		return jsonrpc_error (id, -32602, "Invalid action (expected list, remove, or clear_bypassed)");
	}

	auto               entries = mgr.blocklist_entries ();
	std::ostringstream arr;
	arr << "[";
	bool first = true;
	for (auto const& kv : entries) {
		if (!first) {
			arr << ",";
		}
		first = false;
		arr << "{\"id\":\"" << json_escape (kv.first) << "\",\"reason\":\"" << json_escape (kv.second) << "\"}";
	}
	arr << "]";

	std::ostringstream res;
	res << "{\"ok\":true"
	    << ",\"action\":\"" << json_escape (action) << "\""
	    << ",\"count\":" << entries.size ()
	    << ",\"entries\":" << arr.str ();
	if (action == "remove") {
		res << ",\"id\":\"" << json_escape (target_id) << "\""
		    << ",\"removed\":" << (removed ? "true" : "false");
	}
	res << "}";
	return hx_result (id, "Plug-in blocklist", res.str ());
}

static bool
hx_scan_failure_for_key (ARDOUR::PluginManager& manager, std::string const& key, std::string& reason_out)
{
	if (key.empty ()) {
		return false;
	}
	std::vector<std::shared_ptr<ARDOUR::PluginScanLogEntry> > log;
	manager.scan_log (log);
	for (auto const& entry : log) {
		if (!entry) {
			continue;
		}
		const bool is_fail = (entry->result () & (ARDOUR::PluginScanLogEntry::Error | ARDOUR::PluginScanLogEntry::TimeOut)) != 0;
		if (!is_fail) {
			continue;
		}
		const std::string& p    = entry->path ();
		const std::string  base = Glib::path_get_basename (p);
		/* exact path or bundle-name match only: a substring match let e.g. a healthy
		 * "/x/Foo.vst" be refused because a failed "/x/Foo.vst3" contains it */
		if (p == key || base == key) {
			reason_out = hx_scan_error_reason (entry->log ());
			if (reason_out.empty ()) {
				reason_out = (entry->result () & ARDOUR::PluginScanLogEntry::TimeOut) ? "Plug-in scan timed out" : "Plug-in failed out-of-process scan";
			}
			return true;
		}
	}
	return false;
}

static bool
dispatch_hx_plugin_scan_tool_call (const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "plugin/rescan") {
		response = hx_guarded (id, [&] () { return hx_plugin_rescan (root, id); });
	} else if (tool_name == "plugin/scan_status") {
		response = hx_guarded (id, [&] () { return hx_plugin_scan_status (id); });
	} else if (tool_name == "plugin/blocklist") {
		response = hx_guarded (id, [&] () { return hx_plugin_blocklist (root, id); });
	} else {
		return false;
	}
	return true;
}

/* ==== Hypnomix MIDI Map / Learn (r22-eng-midi-learn): midi_map_learn_start, midi_map_learn_cancel,
 * midi_map_list, midi_map_set, midi_map_remove, midi_map_clear. ==== */

static ARDOUR::ControlProtocol*
hx_get_generic_midi_protocol (bool auto_activate, std::string& err)
{
	ARDOUR::ControlProtocolManager& cpm = ARDOUR::ControlProtocolManager::instance ();
	ARDOUR::ControlProtocolInfo* gm_cpi = nullptr;
	for (auto* cpi : cpm.control_protocol_infos ()) {
		if (cpi && cpi->name == "Generic MIDI") {
			gm_cpi = cpi;
			break;
		}
	}
	if (!gm_cpi) {
		err = "Generic MIDI control surface is not available in this build.";
		return nullptr;
	}
	if (!gm_cpi->active () && auto_activate) {
		if (cpm.activate (*gm_cpi, "MIDI Map") != 0) {
			err = "Could not activate the Generic MIDI control surface.";
			return nullptr;
		}
	}
	if (!gm_cpi->active () || !gm_cpi->protocol) {
		return nullptr;
	}
	if (!gm_cpi->protocol->midi_map_supported ()) {
		err = "Generic MIDI control surface does not support MIDI map.";
		return nullptr;
	}
	return gm_cpi->protocol;
}

static std::string
hx_midi_map_entries_json (ARDOUR::ControlProtocol* cp)
{
	bool learning = false;
	std::string learn_target, learn_error;
	std::vector<ARDOUR::ControlProtocol::MidiMapEntry> entries;
	if (cp) {
		cp->midi_map_learning_status (learning, learn_target, learn_error);
		entries = cp->midi_map_list ();
	}
	std::ostringstream os;
	os << "{\"ok\":true,\"learning\":" << (learning ? "true" : "false");
	if (learning && !learn_target.empty ()) {
		os << ",\"learningTarget\":\"" << json_escape (learn_target) << "\"";
	}
	if (!learn_error.empty ()) {
		os << ",\"lastError\":\"" << json_escape (learn_error) << "\"";
	}
	os << ",\"mappings\":[";
	for (size_t i = 0; i < entries.size (); ++i) {
		const auto& e = entries[i];
		if (i) os << ",";
		os << "{\"id\":\"" << json_escape (e.id) << "\""
		   << ",\"target\":\"" << json_escape (e.target_desc) << "\""
		   << ",\"port\":\"" << json_escape (e.port) << "\""
		   << ",\"channel\":" << e.channel
		   << ",\"kind\":\"" << json_escape (e.msg_kind) << "\""
		   << ",\"number\":" << e.number
		   << ",\"min\":" << e.min_val
		   << ",\"max\":" << e.max_val
		   << ",\"mode\":\"" << json_escape (e.mode) << "\"}";
	}
	os << "]}";
	return os.str ();
}

static std::string
hx_midi_map_learn_start (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	auto args_opt = root.get_child_optional ("params.arguments");
	if (!args_opt) {
		return jsonrpc_error (id, -32602, "Missing arguments for midi_map_learn_start.");
	}
	const pt::ptree& args = *args_opt;
	auto target_opt = args.get_child_optional ("target");
	if (!target_opt) {
		return jsonrpc_error (id, -32602, "target is required for midi_map_learn_start.");
	}
	const pt::ptree& target = *target_opt;
	std::string kind = target.get<std::string> ("kind", "");
	if (kind.empty ()) {
		kind = target.get<std::string> ("type", "");
	}
	std::string port = args.get<std::string> ("port", "");
	int timeout_ms = args.get<int> ("timeout_ms", 30000);
	if (timeout_ms < 500 || timeout_ms > 120000) {
		return jsonrpc_error (id, -32602, "timeout_ms must be between 500 and 120000.");
	}

	std::string track_id = target.get<std::string> ("track_id", target.get<std::string> ("trackId", ""));
	int send_index = target.get<int> ("send_index", target.get<int> ("sendIndex", -1));
	int plugin_index = target.get<int> ("plugin_index", target.get<int> ("pluginIndex", -1));
	int param_index = target.get<int> ("param_index", target.get<int> ("paramIndex", -1));
	std::string transport_action = target.get<std::string> ("action", "");

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, id, kind, port, timeout_ms, track_id, send_index, plugin_index, param_index, transport_action] () -> std::string {
		std::string err;
		ARDOUR::ControlProtocol* cp = hx_get_generic_midi_protocol (true, err);
		if (!cp) {
			return jsonrpc_error (id, -32603, err);
		}

		if (kind == "transport") {
			if (!cp->midi_map_learn_start_transport (transport_action, port, timeout_ms, err)) {
				return jsonrpc_error (id, -32602, err);
			}
			std::ostringstream os;
			os << "{\"ok\":true,\"learning\":true,\"target\":\"transport:" << json_escape (transport_action)
			   << "\",\"port\":\"" << json_escape (port.empty () ? "all" : port)
			   << "\",\"timeout_ms\":" << timeout_ms << "}";
			return hx_result (id, "Listening for MIDI CC or note to map to transport:" + transport_action, os.str ());
		}

		if (track_id.empty ()) {
			return jsonrpc_error (id, -32602, "target.track_id is required for track, send, or plugin targets.");
		}
		std::shared_ptr<ARDOUR::Route> route = sess->route_by_id (PBD::ID (track_id));
		if (!route) {
			return jsonrpc_error (id, -32602, "Track not found: " + track_id);
		}

		std::shared_ptr<PBD::Controllable> ctrl;
		std::string desc;
		if (kind == "gain" || kind == "fader") {
			ctrl = route->gain_control ();
			desc = "track:" + track_id + ":gain";
		} else if (kind == "pan") {
			ctrl = route->pan_azimuth_control ();
			desc = "track:" + track_id + ":pan";
		} else if (kind == "mute") {
			ctrl = route->mute_control ();
			desc = "track:" + track_id + ":mute";
		} else if (kind == "solo") {
			ctrl = route->solo_control ();
			desc = "track:" + track_id + ":solo";
		} else if (kind == "rec_arm" || kind == "rec-arm" || kind == "record_enable") {
			ctrl = route->rec_enable_control ();
			desc = "track:" + track_id + ":rec_arm";
		} else if (kind == "send") {
			if (send_index < 0) {
				return jsonrpc_error (id, -32602, "target.send_index must be a non-negative integer.");
			}
			std::shared_ptr<ARDOUR::Processor> proc = route->nth_send (send_index);
			std::shared_ptr<ARDOUR::Send> send = std::dynamic_pointer_cast<ARDOUR::Send> (proc);
			if (!send) {
				return jsonrpc_error (id, -32602, "Send not found at index " + std::to_string (send_index) + ".");
			}
			ctrl = send->gain_control ();
			desc = "track:" + track_id + ":send:" + std::to_string (send_index);
		} else if (kind == "plugin") {
			if (plugin_index < 0 || param_index < 0) {
				return jsonrpc_error (id, -32602, "target.plugin_index and target.param_index must be non-negative integers.");
			}
			std::shared_ptr<ARDOUR::Processor> proc = route->nth_plugin (plugin_index);
			std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
			if (!pi || !pi->plugin ()) {
				return jsonrpc_error (id, -32602, "Plugin not found at index " + std::to_string (plugin_index) + ".");
			}
			Evoral::Parameter param (ARDOUR::PluginAutomation, 0, (uint32_t) param_index);
			ctrl = pi->automation_control (param, false);
			if (!ctrl) {
				return jsonrpc_error (id, -32602, "Plugin parameter not found at index " + std::to_string (param_index) + ".");
			}
			desc = "track:" + track_id + ":plugin:" + std::to_string (plugin_index) + ":param:" + std::to_string (param_index);
		} else {
			return jsonrpc_error (id, -32602, "Unknown target.kind; expected gain, pan, mute, solo, rec_arm, send, plugin, or transport.");
		}

		if (!ctrl) {
			return jsonrpc_error (id, -32602, "Requested control is not available on this track.");
		}
		if (!cp->midi_map_learn_start (ctrl, desc, port, timeout_ms, err)) {
			return jsonrpc_error (id, -32602, err);
		}
		std::ostringstream os;
		os << "{\"ok\":true,\"learning\":true,\"target\":\"" << json_escape (desc)
		   << "\",\"port\":\"" << json_escape (port.empty () ? "all" : port)
		   << "\",\"timeout_ms\":" << timeout_ms << "}";
		return hx_result (id, "Listening for MIDI CC or note to map to " + desc, os.str ());
	});
}

static std::string
hx_midi_map_learn_cancel (ARDOUR::Session&, PBD::EventLoop* loop, const pt::ptree&, const std::string& id)
{
	return hx_run_on_ui (loop, id, 5000, [id] () -> std::string {
		std::string err;
		ARDOUR::ControlProtocol* cp = hx_get_generic_midi_protocol (false, err);
		bool cancelled = cp ? cp->midi_map_learn_cancel () : false;
		std::string st = std::string ("{\"ok\":true,\"cancelled\":") + (cancelled ? "true" : "false") + "}";
		return hx_result (id, cancelled ? "MIDI learn cancelled." : "No MIDI learn was active.", st);
	});
}

static std::string
hx_midi_map_list (ARDOUR::Session&, PBD::EventLoop* loop, const pt::ptree&, const std::string& id)
{
	return hx_run_on_ui (loop, id, 5000, [id] () -> std::string {
		std::string err;
		ARDOUR::ControlProtocol* cp = hx_get_generic_midi_protocol (false, err);
		std::string st = hx_midi_map_entries_json (cp);
		return hx_result (id, "MIDI mappings listed.", st);
	});
}

static std::string
hx_midi_map_set (ARDOUR::Session&, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	auto args_opt = root.get_child_optional ("params.arguments");
	if (!args_opt) {
		return jsonrpc_error (id, -32602, "Missing arguments for midi_map_set.");
	}
	const pt::ptree& args = *args_opt;
	std::string map_id = args.get<std::string> ("id", args.get<std::string> ("mapping_id", ""));
	if (map_id.empty ()) {
		return jsonrpc_error (id, -32602, "id is required for midi_map_set.");
	}
	bool has_min = (bool) args.get_optional<float> ("min");
	bool has_max = (bool) args.get_optional<float> ("max");
	float min_val = args.get<float> ("min", 0.0f);
	float max_val = args.get<float> ("max", 1.0f);
	std::string mode = args.get<std::string> ("mode", "");

	return hx_run_on_ui (loop, id, 5000, [id, map_id, has_min, min_val, has_max, max_val, mode] () -> std::string {
		std::string err;
		ARDOUR::ControlProtocol* cp = hx_get_generic_midi_protocol (false, err);
		if (!cp) {
			return jsonrpc_error (id, -32602, "No MIDI mappings are active.");
		}
		if (!cp->midi_map_set (map_id, has_min, min_val, has_max, max_val, mode, err)) {
			return jsonrpc_error (id, -32602, err);
		}
		return hx_result (id, "Updated MIDI mapping " + map_id, hx_midi_map_entries_json (cp));
	});
}

static std::string
hx_midi_map_remove (ARDOUR::Session&, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	auto args_opt = root.get_child_optional ("params.arguments");
	if (!args_opt) {
		return jsonrpc_error (id, -32602, "Missing arguments for midi_map_remove.");
	}
	std::string map_id = args_opt->get<std::string> ("id", args_opt->get<std::string> ("mapping_id", ""));
	if (map_id.empty ()) {
		return jsonrpc_error (id, -32602, "id is required for midi_map_remove.");
	}
	return hx_run_on_ui (loop, id, 5000, [id, map_id] () -> std::string {
		std::string err;
		ARDOUR::ControlProtocol* cp = hx_get_generic_midi_protocol (false, err);
		if (!cp) {
			return jsonrpc_error (id, -32602, "No MIDI mappings are active.");
		}
		if (!cp->midi_map_remove (map_id, err)) {
			return jsonrpc_error (id, -32602, err);
		}
		return hx_result (id, "Removed MIDI mapping " + map_id, hx_midi_map_entries_json (cp));
	});
}

static std::string
hx_midi_map_clear (ARDOUR::Session&, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	auto args_opt = root.get_child_optional ("params.arguments");
	bool confirm = args_opt ? args_opt->get<bool> ("confirm", false) : false;
	if (!confirm) {
		return jsonrpc_error (id, -32602, "Pass confirm: true to clear all MIDI mappings.");
	}
	return hx_run_on_ui (loop, id, 5000, [id] () -> std::string {
		std::string err;
		ARDOUR::ControlProtocol* cp = hx_get_generic_midi_protocol (false, err);
		int removed = cp ? cp->midi_map_clear () : 0;
		std::string st = "{\"ok\":true,\"removed\":" + std::to_string (removed) + "}";
		return hx_result (id, "Cleared " + std::to_string (removed) + " MIDI mapping(s).", st);
	});
}

static bool
dispatch_hx_midi_map_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "midi_map/learn_start") {
		response = hx_guarded (id, [&] () { return hx_midi_map_learn_start (session, loop, root, id); });
	} else if (tool_name == "midi_map/learn_cancel") {
		response = hx_guarded (id, [&] () { return hx_midi_map_learn_cancel (session, loop, root, id); });
	} else if (tool_name == "midi_map/list") {
		response = hx_guarded (id, [&] () { return hx_midi_map_list (session, loop, root, id); });
	} else if (tool_name == "midi_map/set") {
		response = hx_guarded (id, [&] () { return hx_midi_map_set (session, loop, root, id); });
	} else if (tool_name == "midi_map/remove") {
		response = hx_guarded (id, [&] () { return hx_midi_map_remove (session, loop, root, id); });
	} else if (tool_name == "midi_map/clear") {
		response = hx_guarded (id, [&] () { return hx_midi_map_clear (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix plug-in scan ---- */

/* ==== Hypnomix freeze (LIVE_GAPS #23): track_freeze_state (read-only), track_freeze, track_unfreeze.
 * One block with its own dispatcher (dispatch_hx_freeze_tool_call). Neither freeze nor unfreeze is an undo
 * step (matching the editor); track_unfreeze is the way back. ==== */

struct HxFreezeJob {
	std::string             track_id;
	ARDOUR::InterThreadInfo itt;
	std::thread             worker;
	std::atomic<bool>       finished{ false };
};

static std::mutex                   hx_freeze_mutex;
static std::shared_ptr<HxFreezeJob> hx_freeze_active;

static const char*
hx_freeze_state_name (ARDOUR::Track::FreezeState st)
{
	switch (st) {
		case ARDOUR::Track::Frozen:
			return "frozen";
		case ARDOUR::Track::UnFrozen:
			return "unfrozen";
		case ARDOUR::Track::NoFreeze:
		default:
			return "no";
	}
}

static std::string
hx_freeze_state_json (std::shared_ptr<ARDOUR::Track> const& track)
{
	const std::string                tid = track->id ().to_s ();
	const ARDOUR::Track::FreezeState st  = track->freeze_state ();

	bool  freezing = false;
	float progress = 0.0f;
	{
		std::lock_guard<std::mutex> lk (hx_freeze_mutex);
		if (hx_freeze_active && hx_freeze_active->track_id == tid && !hx_freeze_active->finished.load ()) {
			freezing = true;
			progress = hx_freeze_active->itt.progress;
		}
	}

	std::ostringstream o;
	o << "{\"trackId\":\"" << json_escape (tid) << "\""
	  << ",\"name\":\"" << json_escape (track->name ()) << "\""
	  << ",\"state\":\"" << hx_freeze_state_name (st) << "\""
	  << ",\"frozen\":" << (st == ARDOUR::Track::Frozen ? "true" : "false")
	  << ",\"freezing\":" << (freezing ? "true" : "false");
	if (freezing) {
		o << ",\"progress\":" << progress;
	}
	if (st == ARDOUR::Track::Frozen) {
		std::shared_ptr<ARDOUR::Playlist> cur_pl = track->playlist ();
		o << ",\"playlist\":\"" << json_escape (cur_pl ? cur_pl->name () : std::string ()) << "\""
		  << ",\"originalPlaylist\":\"" << json_escape (track->freeze_playlist_name ()) << "\"";

		const std::vector<PBD::ID> frozen_ids = track->frozen_processor_ids ();
		o << ",\"processorsFrozen\":[";
		bool first = true;
		track->foreach_processor ([&] (std::weak_ptr<ARDOUR::Processor> wp) {
			std::shared_ptr<ARDOUR::Processor> p = wp.lock ();
			if (!p || !std::dynamic_pointer_cast<ARDOUR::PluginInsert> (p)) {
				return;
			}
			for (PBD::ID const& fid : frozen_ids) {
				if (p->id () == fid) {
					if (!first) {
						o << ",";
					}
					first = false;
					o << "{\"id\":\"" << json_escape (p->id ().to_s ()) << "\""
					  << ",\"name\":\"" << json_escape (p->name ()) << "\"}";
					break;
				}
			}
		});
		o << "]";
	}
	o << "}";
	return o.str ();
}

static std::string
hx_track_freeze_state (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string rid = hx_arg_string (root, { "track_id", "trackId" }).value_or ("");
	if (rid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, rid, id] () -> std::string {
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, rid);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track not found.");
		}
		std::shared_ptr<ARDOUR::Track> track = std::dynamic_pointer_cast<ARDOUR::Track> (route);
		if (!track) {
			return jsonrpc_error (id, -32602, "Cannot inspect freeze state of a bus or master; only tracks can be frozen.");
		}
		const std::string st = hx_freeze_state_json (track);
		return hx_result (id, std::string ("Freeze state: ") + hx_freeze_state_name (track->freeze_state ()), st);
	});
}

static std::string
hx_track_freeze (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId", "wait_ms", "waitMs" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string rid = hx_arg_string (root, { "track_id", "trackId" }).value_or ("");
	if (rid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	std::optional<double> wait_ms_opt;
	if (!hx_arg_number (root, { "wait_ms", "waitMs" }, wait_ms_opt)) {
		return jsonrpc_error (id, -32602, "wait_ms must be a number");
	}
	const int wait_ms = wait_ms_opt ? std::max (0, std::min (120000, (int)llround (*wait_ms_opt))) : 30000;

	{
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		if (hx_export_active) {
			return jsonrpc_error (id, -32003, "Cannot freeze while an export or bounce is running.");
		}
	}
	{
		std::lock_guard<std::mutex> lk (hx_freeze_mutex);
		if (hx_freeze_active && !hx_freeze_active->finished.load ()) {
			return jsonrpc_error (id, -32003, "Another track freeze is already running.");
		}
		hx_freeze_active.reset (); /* a finished job (its worker is detached) */
	}

	if (!hx_settle_queued_changes (session, loop, 10000)) {
		PBD::warning << "MCPHttp: track_freeze: queued changes did not settle within 10 s; continuing" << endmsg;
	}

	std::shared_ptr<ARDOUR::AudioTrack> at;
	ARDOUR::Session*                    sess = &session;
	std::string                         prep_err = hx_run_on_ui (loop, id, 10000, [sess, rid, id, &at] () -> std::string {
		ARDOUR::Session& s = *sess;
		if (s.actively_recording ()) {
			return jsonrpc_error (id, -32003, "Cannot freeze while recording; stop recording first.");
		}
		if (s.get_export_status ()->running ()) {
			return jsonrpc_error (id, -32003, "Cannot freeze while an export or bounce is running.");
		}
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (s, rid);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track not found.");
		}
		std::shared_ptr<ARDOUR::Track> track = std::dynamic_pointer_cast<ARDOUR::Track> (route);
		if (!track) {
			return jsonrpc_error (id, -32602, "Cannot freeze a bus or master; only audio tracks can be frozen.");
		}
		at = std::dynamic_pointer_cast<ARDOUR::AudioTrack> (track);
		if (!at) {
			return jsonrpc_error (id, -32602, "Only audio tracks can be frozen; bounce the MIDI track to audio instead.");
		}
		if (at->freeze_state () == ARDOUR::Track::Frozen) {
			return jsonrpc_error (id, -32602, "Track is already frozen.");
		}
		std::shared_ptr<ARDOUR::Playlist> pl = at->playlist ();
		if (!pl || pl->empty ()) {
			return jsonrpc_error (id, -32602, "Cannot freeze a track with no regions.");
		}
		if (!at->bounceable (at->main_outs (), true)) {
			return jsonrpc_error (id, -32602, "Cannot freeze this track because its signal changes channel count before the output.");
		}
		if (!s.transport_stopped ()) {
			s.request_stop ();
			int timeout = 40;
			while (!s.transport_stopped () && --timeout > 0) {
				std::this_thread::sleep_for (std::chrono::microseconds (std::max<unsigned long> (1000, s.engine ().usecs_per_cycle ())));
			}
			if (!s.transport_stopped ()) {
				return jsonrpc_error (id, -32003, "Transport could not be stopped before freezing.");
			}
		}
		return std::string ();
	});
	if (!prep_err.empty ()) {
		return prep_err;
	}

	std::shared_ptr<HxFreezeJob> job (new HxFreezeJob);
	job->track_id = at->id ().to_s ();
	{
		std::lock_guard<std::mutex> lk (hx_freeze_mutex);
		hx_freeze_active = job;
	}

	job->worker = std::thread ([job, at] () {
		Temporal::TempoMap::SharedPtr tmap (Temporal::TempoMap::fetch ());
		ARDOUR::SessionEvent::create_per_thread_pool ("freeze events", 64);
		at->freeze_me (job->itt);
		job->itt.done = true;
		job->finished.store (true);
	});
	/* detached, as a job left running past wait_ms is never joined: a joinable std::thread in the static
	 * hx_freeze_active would call std::terminate at exit. The lambda holds job and the track until done. */
	job->worker.detach ();

	const auto deadline = std::chrono::steady_clock::now () + std::chrono::milliseconds (wait_ms);
	while (!job->finished.load () && std::chrono::steady_clock::now () < deadline && !hx_stopping.load ()) {
		std::this_thread::sleep_for (std::chrono::milliseconds (25));
	}

	if (!job->finished.load ()) {
		std::string st = hx_freeze_state_json (at);
		st.insert (st.size () - 1, ",\"undoable\":false");
		return hx_result (id, "Freeze still running (poll track_freeze_state)", st);
	}

	{
		std::lock_guard<std::mutex> lk (hx_freeze_mutex);
		if (hx_freeze_active == job) {
			hx_freeze_active.reset ();
		}
	}

	return hx_run_on_ui (loop, id, 5000, [at, id] () -> std::string {
		if (at->freeze_state () != ARDOUR::Track::Frozen) {
			return jsonrpc_error (id, -32000, "Track freeze did not complete.");
		}
		std::string st = hx_freeze_state_json (at);
		const bool  at_send = at->has_external_redirects ();
		st.insert (st.size () - 1, std::string (",\"undoable\":false,\"stoppedAtSend\":") + (at_send ? "true" : "false"));
		return hx_result (id, at_send ? "Track frozen up to its first send, insert or sidechain (not an undo step; use track_unfreeze to restore)"
		                              : "Track frozen (not an undo step; use track_unfreeze to restore)", st);
	});
}

static std::string
hx_track_unfreeze (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string rid = hx_arg_string (root, { "track_id", "trackId" }).value_or ("");
	if (rid.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	{
		std::lock_guard<std::mutex> lk (hx_freeze_mutex);
		if (hx_freeze_active && !hx_freeze_active->finished.load ()) {
			return jsonrpc_error (id, -32003, "A track freeze is currently running; wait for it to finish.");
		}
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, rid, id] () -> std::string {
		ARDOUR::Session& s = *sess;
		if (s.actively_recording ()) {
			return jsonrpc_error (id, -32003, "Cannot unfreeze while recording; stop recording first.");
		}
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (s, rid);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track not found.");
		}
		std::shared_ptr<ARDOUR::Track> track = std::dynamic_pointer_cast<ARDOUR::Track> (route);
		if (!track) {
			return jsonrpc_error (id, -32602, "Cannot unfreeze a bus or master; only tracks can be frozen.");
		}
		if (track->freeze_state () != ARDOUR::Track::Frozen) {
			return jsonrpc_error (id, -32602, "Track is not frozen.");
		}
		track->unfreeze ();
		std::string st = hx_freeze_state_json (track);
		st.insert (st.size () - 1, ",\"undoable\":false");
		return hx_result (id, "Track unfrozen (not an undo step)", st);
	});
}

static bool
dispatch_hx_freeze_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "track/freeze_state") {
		response = hx_guarded (id, [&] () { return hx_track_freeze_state (session, loop, root, id); });
	} else if (tool_name == "track/freeze") {
		response = hx_guarded (id, [&] () { return hx_track_freeze (session, loop, root, id); });
	} else if (tool_name == "track/unfreeze") {
		response = hx_guarded (id, [&] () { return hx_track_unfreeze (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix freeze ---- */
/* ---- end of Hypnomix MIDI Map / Learn ---- */

/* ==== Hypnomix session files: session_save_as, session_save_template, session_list_templates ====
 * One block with its own dispatcher so merges with other Hypnomix tool blocks stay easy. */

static bool
hxsf_arg_str (const pt::ptree& root, const std::string& key, std::string& out)
{
	auto args = root.get_child_optional ("params.arguments");
	if (!args) {
		return false;
	}
	auto v = args->get_optional<std::string> (key);
	if (!v) {
		return false;
	}
	out = *v;
	return true;
}

static bool
hxsf_valid_single_name (const std::string& name)
{
	if (name.empty () || name == "." || name == "..") {
		return false;
	}
	if (name.find ('/') != std::string::npos || name.find ('\\') != std::string::npos || name.find ("..") != std::string::npos) {
		return false;
	}
	return true;
}

static std::string
hx_session_save_as (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "new_name", "folder", "copy_media", "switch_to" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::string new_name;
	if (!hxsf_arg_str (root, "new_name", new_name) || !hxsf_valid_single_name (new_name)) {
		return jsonrpc_error (id, -32602, "new_name must be a non-empty session name without path separators");
	}
	std::string folder;
	hxsf_arg_str (root, "folder", folder);
	const bool copy_media = hx_arg_bool (root, { "copy_media" }, true);
	const bool switch_to  = hx_arg_bool (root, { "switch_to" }, true);

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 60000, [sess, id, new_name, folder, copy_media, switch_to] () -> std::string {
		std::string parent_folder = folder;
		if (parent_folder.empty ()) {
			std::string cur_dir = sess->path ();
			while (cur_dir.size () > 1 && (cur_dir.back () == '/' || cur_dir.back () == '\\')) {
				cur_dir.pop_back ();
			}
			parent_folder = Glib::path_get_dirname (cur_dir);
		}
		if (!Glib::file_test (parent_folder, Glib::FILE_TEST_IS_DIR)) {
			return jsonrpc_error (id, -32602, "Target parent folder does not exist");
		}
		const std::string legal_name = ARDOUR::legalize_for_path (new_name);
		if (legal_name.empty ()) {
			return jsonrpc_error (id, -32602, "new_name is not a valid folder name");
		}
		const std::string target_dir = Glib::build_filename (parent_folder, legal_name);
		if (Glib::file_test (target_dir, Glib::FILE_TEST_EXISTS)) {
			return jsonrpc_error (id, -32602, "Target session folder already exists");
		}

		ARDOUR::Session::SaveAs sa;
		sa.new_parent_folder = parent_folder;
		sa.new_name          = new_name;
		sa.switch_to         = switch_to;
		sa.include_media     = true;
		sa.copy_media        = copy_media;
		/* as the Save As dialog's default: files from outside the session folder stay
		 * where they are (copy_external re-points the open session's sources, which
		 * would leave the original pointing into the copy when switch_to is false) */
		sa.copy_external     = false;

		if (sess->save_as (sa) != 0) {
			const std::string why = sa.failure_message.empty () ? std::string ("Save As failed") : sa.failure_message;
			return jsonrpc_error (id, -32000, why);
		}

		std::ostringstream st;
		st << "{"
		   << "\"name\":\"" << json_escape (sa.new_name) << "\","
		   << "\"folder\":\"" << json_escape (sa.final_session_folder_name) << "\","
		   << "\"copyMedia\":" << (copy_media ? "true" : "false") << ","
		   << "\"switchTo\":" << (switch_to ? "true" : "false") << ","
		   << "\"currentSessionName\":\"" << json_escape (sess->name ()) << "\","
		   << "\"currentSessionPath\":\"" << json_escape (sess->path ()) << "\","
		   << "\"undoable\":false"
		   << "}";
		return hx_result (id, string_compose ("Saved session as \"%1\"%2", sa.new_name, switch_to ? " (switched)" : ""), st.str ());
	});
}

static std::string
hx_session_save_template (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "name", "description", "overwrite" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::string name;
	if (!hxsf_arg_str (root, "name", name) || !hxsf_valid_single_name (name) || Glib::path_is_absolute (name)) {
		return jsonrpc_error (id, -32602, "name must be a non-empty template name without path separators");
	}
	std::string description;
	hxsf_arg_str (root, "description", description);
	const bool overwrite = hx_arg_bool (root, { "overwrite" }, false);

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 30000, [sess, id, name, description, overwrite] () -> std::string {
		const int rc = sess->save_template (name, description, overwrite);
		if (rc == -2) {
			return jsonrpc_error (id, -32602, "Template already exists (pass overwrite: true to replace it)");
		}
		if (rc != 0) {
			return jsonrpc_error (id, -32000, "Failed to save session template");
		}
		std::ostringstream st;
		st << "{"
		   << "\"name\":\"" << json_escape (name) << "\","
		   << "\"description\":\"" << json_escape (description) << "\","
		   << "\"path\":\"" << json_escape (name) << "\","
		   << "\"overwritten\":" << (overwrite ? "true" : "false")
		   << "}";
		return hx_result (id, string_compose ("Saved session template \"%1\"", name), st.str ());
	});
}

static std::string
hx_session_list_templates (ARDOUR::Session& /*session*/, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, {}, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	return hx_run_on_ui (loop, id, 10000, [id] () -> std::string {
		std::string user_dir = ARDOUR::user_template_directory ();
		while (user_dir.size () > 1 && (user_dir.back () == '/' || user_dir.back () == '\\')) {
			user_dir.pop_back ();
		}

		std::vector<ARDOUR::TemplateInfo> user_templates;
		if (Glib::file_test (user_dir, Glib::FILE_TEST_IS_DIR)) {
			Glib::Dir dir (user_dir);
			for (auto it = dir.begin (); it != dir.end (); ++it) {
				const std::string entry = *it;
				if (entry.empty () || entry[0] == '.') {
					continue;
				}
				const std::string full_dir = Glib::build_filename (user_dir, entry);
				if (!Glib::file_test (full_dir, Glib::FILE_TEST_IS_DIR)) {
					continue;
				}
				const std::string tmpl_file = ARDOUR::session_template_dir_to_file (full_dir);
				if (!Glib::file_test (tmpl_file, Glib::FILE_TEST_IS_REGULAR)) {
					continue;
				}
				ARDOUR::TemplateInfo info;
				info.name = entry;
				info.path = entry;
				XMLTree tree;
				if (tree.read (tmpl_file.c_str ()) && tree.root ()) {
					XMLNode* desc = tree.root ()->child ("description");
					if (desc) {
						info.description = desc->attribute_value ();
					}
				}
				user_templates.push_back (info);
			}
			std::sort (user_templates.begin (), user_templates.end ());
		}

		std::ostringstream st;
		st << "{\"templates\":[";
		for (size_t i = 0; i < user_templates.size (); ++i) {
			if (i > 0) {
				st << ",";
			}
			st << "{"
			   << "\"name\":\"" << json_escape (user_templates[i].name) << "\","
			   << "\"description\":\"" << json_escape (user_templates[i].description) << "\","
			   << "\"path\":\"" << json_escape (user_templates[i].path) << "\""
			   << "}";
		}
		st << "],\"count\":" << user_templates.size () << "}";
		return hx_result (id, string_compose ("%1 user template(s)", user_templates.size ()), st.str ());
	});
}

static bool
dispatch_hx_session_files_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "session/save_as") {
		response = hx_guarded (id, [&] () { return hx_session_save_as (session, loop, root, id); });
	} else if (tool_name == "session/save_template") {
		response = hx_guarded (id, [&] () { return hx_session_save_template (session, loop, root, id); });
	} else if (tool_name == "session/list_templates") {
		response = hx_guarded (id, [&] () { return hx_session_list_templates (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix session files ---- */

/* ==== Hypnomix region extras: region/rename, region/consolidate, track/set_delay.
 * One block with its own dispatcher (dispatch_hx_region_extras_tool_call). ==== */

static std::string
hx_region_rename (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "region_id", "regionId", "id", "name", "newName" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::string region_id = hx_arg_string (root, { "region_id", "regionId", "id" }).value_or ("");
	std::string new_name  = hx_arg_string (root, { "name", "newName" }).value_or ("");
	if (region_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing region_id");
	}
	if (new_name.empty ()) {
		return jsonrpc_error (id, -32602, "Missing name");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, id, region_id, new_name] () -> std::string {
		std::shared_ptr<ARDOUR::Region> region = ARDOUR::RegionFactory::region_by_id (PBD::ID (region_id));
		if (!region) {
			return jsonrpc_error (id, -32602, "Region not found: " + region_id);
		}
		const std::string old_name = region->name ();
		sess->begin_reversible_command ("rename region");
		region->clear_changes ();
		region->set_name (new_name);
		sess->add_command (new PBD::StatefulDiffCommand (region));
		sess->commit_reversible_command ();
		sess->set_dirty ();

		std::ostringstream ss;
		ss << "{\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
		   << ",\"oldName\":\"" << json_escape (old_name) << "\""
		   << ",\"name\":\"" << json_escape (region->name ()) << "\""
		   << ",\"undoable\":true}";
		return hx_result (id, "Region renamed", ss.str ());
	});
}

static std::string
hx_track_set_delay (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "track_id", "trackId", "id", "ms" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::string           track_id = hx_arg_string (root, { "track_id", "trackId", "id" }).value_or ("");
	std::optional<double> ms_opt;
	if (!hx_arg_number (root, { "ms" }, ms_opt)) {
		return jsonrpc_error (id, -32602, "Invalid ms");
	}
	if (track_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	if (!ms_opt || !std::isfinite (*ms_opt)) {
		return jsonrpc_error (id, -32602, "Missing or invalid ms");
	}
	const double ms = *ms_opt;
	if (ms < -1000.0 || ms > 1000.0) {
		return jsonrpc_error (id, -32602, "ms must be between -1000 and 1000");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, id, track_id, ms] () -> std::string {
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, track_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track not found: " + track_id);
		}
		const double old_ms = route->track_delay_ms ();
		route->set_track_delay_ms (ms);

		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (route->id ().to_s ()) << "\""
		   << ",\"trackName\":\"" << json_escape (route->name ()) << "\""
		   << ",\"delayMs\":" << route->track_delay_ms ()
		   << ",\"previousDelayMs\":" << old_ms
		   << ",\"delaySamples\":" << route->track_delay_samples ()
		   << "}";
		return hx_result (id, "Track delay updated", ss.str ());
	});
}

static bool
dispatch_hx_region_extras_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "region/rename" || tool_name == "region_rename") {
		response = hx_guarded (id, [&] () { return hx_region_rename (session, loop, root, id); });
	} else if (tool_name == "track/set_delay" || tool_name == "track_set_delay") {
		response = hx_guarded (id, [&] () { return hx_track_set_delay (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix region extras ---- */

/* ========================================================================
 * Hypnomix region edits: region_reverse, region_slip
 * ======================================================================== */

static std::string
hx_region_reverse (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string err;
	if (!hx_audio_region (root, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	ARDOUR::Session* sess = &session;
	pt::ptree        args = root;
	return hx_run_on_ui (loop, id, 60000, [sess, args, id] () -> std::string {
		std::string err;
		std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (args, err);
		if (!ar) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::Playlist> playlist = ar->playlist ();
		if (!playlist) {
			return jsonrpc_error (id, -32602, "Region is not on a track playlist");
		}
		const std::string old_id = ar->id ().to_s ();

		ARDOUR::Reverse rev (*sess);
		if (ar->apply (rev, 0) != 0 || rev.results.empty ()) {
			return jsonrpc_error (id, -32000, "Failed to reverse audio region");
		}

		playlist->clear_changes ();
		playlist->clear_owned_changes ();
		sess->begin_reversible_command ("reverse region");
		playlist->freeze ();
		std::shared_ptr<ARDOUR::Region> new_region = rev.results.front ();
		playlist->replace_region (ar, new_region, new_region->position ());
		for (size_t i = 1; i < rev.results.size (); ++i) {
			playlist->add_region (rev.results[i], rev.results[i]->position ());
		}
		playlist->thaw ();
		std::vector<PBD::Command*> cmds;
		playlist->rdiff (cmds);
		sess->add_commands (cmds);
		sess->add_command (new PBD::StatefulDiffCommand (playlist));
		sess->commit_reversible_command ();

		std::ostringstream st;
		st << "{\"previousRegionId\":\"" << json_escape (old_id) << "\""
		   << ",\"regionId\":\"" << json_escape (new_region->id ().to_s ()) << "\""
		   << ",\"name\":\"" << json_escape (new_region->name ()) << "\""
		   << ",\"positionSamples\":" << new_region->position_sample ()
		   << ",\"startSamples\":" << new_region->start_sample ()
		   << ",\"lengthSamples\":" << new_region->length_samples ()
		   << ",\"sampleRate\":" << (long long)sess->sample_rate ()
		   << ",\"undoable\":true}";
		return hx_result (id, string_compose ("Reversed region %1 -> %2; one undo step", old_id, new_region->id ().to_s ()), st.str ());
	});
}

static std::string
hx_region_slip (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string err;
	if (!hx_audio_region (root, err)) {
		return jsonrpc_error (id, -32602, err);
	}
	std::optional<double> delta_opt;
	if (!hx_arg_number (root, { "delta_samples", "deltaSamples" }, delta_opt) || !delta_opt) {
		return jsonrpc_error (id, -32602, "Missing or invalid delta_samples (must be an integer)");
	}
	/* both bounds exclusive: (double) of the int64 max rounds up to 2^63, and -min does not fit */
	if (std::floor (*delta_opt) != *delta_opt || *delta_opt <= (double)std::numeric_limits<samplepos_t>::min () || *delta_opt >= (double)std::numeric_limits<samplepos_t>::max ()) {
		return jsonrpc_error (id, -32602, "delta_samples must be an integer");
	}
	const samplepos_t delta = (samplepos_t)llround (*delta_opt);

	ARDOUR::Session* sess = &session;
	pt::ptree        args = root;
	return hx_run_on_ui (loop, id, 10000, [sess, args, id, delta] () -> std::string {
		std::string err;
		std::shared_ptr<ARDOUR::AudioRegion> ar = hx_audio_region (args, err);
		if (!ar) {
			return jsonrpc_error (id, -32602, err);
		}
		if (ar->has_warp_map ()) {
			return jsonrpc_error (id, -32602, "Cannot slip a warped region: clear the warp map first");
		}
		if (ar->locked () || ar->position_locked () || ar->video_locked ()) {
			return jsonrpc_error (id, -32602, "Region is locked");
		}

		const samplepos_t old_start = ar->start_sample ();
		const samplecnt_t len       = ar->length_samples ();
		if (delta < 0 && old_start < -delta) {
			return jsonrpc_error (id, -32602, "Slip moves past the start of the source");
		}
		if (delta > 0 && old_start > std::numeric_limits<samplepos_t>::max () - delta) {
			return jsonrpc_error (id, -32602, "Slip moves past the end of the source");
		}
		const samplepos_t new_start = old_start + delta;
		if (new_start < 0) {
			return jsonrpc_error (id, -32602, "Slip moves past the start of the source");
		}
		for (uint32_t n = 0; n < ar->n_channels (); ++n) {
			const samplecnt_t src_len = ar->source_length (n).samples ();
			if (len > src_len || new_start > src_len - len) {
				return jsonrpc_error (id, -32602, "Slip moves past the end of the source");
			}
		}

		if (delta != 0) {
			sess->begin_reversible_command ("slip region");
			ar->clear_changes ();
			ar->set_start (Temporal::timepos_t (new_start));
			sess->add_command (new PBD::StatefulDiffCommand (ar));
			sess->commit_reversible_command ();
		}

		std::ostringstream st;
		st << "{\"regionId\":\"" << json_escape (ar->id ().to_s ()) << "\""
		   << ",\"positionSamples\":" << ar->position_sample ()
		   << ",\"previousStartSamples\":" << old_start
		   << ",\"startSamples\":" << ar->start_sample ()
		   << ",\"lengthSamples\":" << ar->length_samples ()
		   << ",\"deltaSamples\":" << delta
		   << ",\"sampleRate\":" << (long long)sess->sample_rate ()
		   << ",\"undoable\":" << (delta != 0 ? "true" : "false") << "}";
		return hx_result (id, string_compose ("Slipped region %1 by %2 samples (start %3 -> %4); one undo step", ar->id ().to_s (), delta, old_start, ar->start_sample ()), st.str ());
	});
}

static bool
dispatch_hx_region_edits_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "region/reverse" || tool_name == "region_reverse") {
		response = hx_guarded (id, [&] () { return hx_region_reverse (session, loop, root, id); });
	} else if (tool_name == "region/slip" || tool_name == "region_slip") {
		response = hx_guarded (id, [&] () { return hx_region_slip (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix region edits ---- */

/* ==== Hypnomix time: session_insert_time, session_delete_time. One block with its own dispatcher
 * (dispatch_hx_time_tool_call). Mirrors Editor::insert_time and Editor::remove_time without the GUI,
 * as one reversible command (including the tempo map change when move_tempo is true). ==== */

static bool
hx_time_resolve_tracks (ARDOUR::Session& sess, const pt::ptree& root, std::vector<std::shared_ptr<ARDOUR::Route>>& out, std::string& err)
{
	out.clear ();
	auto args_opt = root.get_child_optional ("params.arguments");
	auto trk_opt  = args_opt ? args_opt->get_child_optional ("tracks") : boost::optional<const pt::ptree&> ();
	auto all      = sess.get_routes ();
	if (!trk_opt) {
		for (auto const& r : *all) {
			if (!r || r->is_monitor () || r->is_auditioner () || r->presentation_info ().hidden ()) {
				continue;
			}
			out.push_back (r);
		}
		return true;
	}
	std::set<ARDOUR::Route*> seen;
	for (auto const& item : *trk_opt) {
		const std::string key = item.second.get_value<std::string> ();
		std::shared_ptr<ARDOUR::Route> found;
		for (auto const& r : *all) {
			if (!r) {
				continue;
			}
			if (r->id ().to_s () == key || r->name () == key) {
				found = r;
				break;
			}
		}
		if (!found) {
			err = "track not found: " + key;
			return false;
		}
		if (seen.insert (found.get ()).second) {
			out.push_back (found);
		}
	}
	return true;
}

static std::string
hx_session_insert_time (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "at_sample", "at_bar", "length_samples", "length_bars", "tracks", "move_markers", "move_tempo", "move_automation", "split" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::optional<double> at_sample, at_bar, length_samples, length_bars;
	if (!hx_arg_number (root, { "at_sample" }, at_sample) || !hx_arg_number (root, { "at_bar" }, at_bar) ||
	    !hx_arg_number (root, { "length_samples" }, length_samples) || !hx_arg_number (root, { "length_bars" }, length_bars)) {
		return jsonrpc_error (id, -32602, "at_sample, at_bar, length_samples and length_bars must be numbers");
	}
	if ((bool)at_sample == (bool)at_bar) {
		return jsonrpc_error (id, -32602, "provide exactly one of at_sample or at_bar");
	}
	if ((bool)length_samples == (bool)length_bars) {
		return jsonrpc_error (id, -32602, "provide exactly one of length_samples or length_bars");
	}
	if (at_sample && (*at_sample < 0 || std::floor (*at_sample) != *at_sample)) {
		return jsonrpc_error (id, -32602, "at_sample must be a non-negative integer");
	}
	if (at_bar && (*at_bar < 1 || std::floor (*at_bar) != *at_bar || *at_bar > 100000)) {
		return jsonrpc_error (id, -32602, "at_bar must be a whole number from 1");
	}
	if (length_samples && (*length_samples <= 0 || std::floor (*length_samples) != *length_samples)) {
		return jsonrpc_error (id, -32602, "length_samples must be a positive integer");
	}
	if (length_bars && (*length_bars <= 0 || std::floor (*length_bars) != *length_bars || *length_bars > 100000)) {
		return jsonrpc_error (id, -32602, "length_bars must be a positive whole number");
	}

	const bool move_markers    = hx_arg_bool (root, { "move_markers" }, true);
	const bool move_tempo      = hx_arg_bool (root, { "move_tempo" }, true);
	const bool move_automation = hx_arg_bool (root, { "move_automation" }, true);
	const bool split           = hx_arg_bool (root, { "split" }, true);

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 15000, [sess, &root, id, at_sample, at_bar, length_samples, length_bars, move_markers, move_tempo, move_automation, split] () -> std::string {
		std::vector<std::shared_ptr<ARDOUR::Route>> routes;
		std::string                                 err;
		if (!hx_time_resolve_tracks (*sess, root, routes, err)) {
			return jsonrpc_error (id, -32602, err);
		}

		Temporal::TempoMap::SharedPtr tm           = Temporal::TempoMap::fetch ();
		ARDOUR::samplepos_t           start_sample = 0;
		if (at_bar) {
			start_sample = tm->sample_at (Temporal::BBT_Argument ((int)*at_bar, 1, 0));
		} else {
			start_sample = (ARDOUR::samplepos_t)std::llround (*at_sample);
		}

		ARDOUR::samplecnt_t len_samples = 0;
		if (length_bars) {
			const int           lb = (int)*length_bars;
			ARDOUR::samplepos_t end_sample;
			if (at_bar) {
				end_sample = tm->sample_at (Temporal::BBT_Argument ((int)*at_bar + lb, 1, 0));
			} else {
				const Temporal::BBT_Time b = tm->bbt_at (Temporal::timepos_t (start_sample));
				end_sample                 = tm->sample_at (Temporal::BBT_Argument (b.bars + lb, b.beats, b.ticks));
			}
			len_samples = end_sample - start_sample;
		} else {
			len_samples = (ARDOUR::samplecnt_t)std::llround (*length_samples);
		}
		if (len_samples <= 0) {
			return jsonrpc_error (id, -32602, "computed insert length must be positive");
		}

		const Temporal::timepos_t pos (start_sample);
		const Temporal::timecnt_t distance (len_samples, pos);

		sess->begin_reversible_command ("insert time");

		std::set<std::shared_ptr<ARDOUR::Playlist>> playlists;
		for (auto const& r : routes) {
			std::shared_ptr<ARDOUR::Track> trk = std::dynamic_pointer_cast<ARDOUR::Track> (r);
			if (trk && trk->playlist ()) {
				playlists.insert (trk->playlist ());
			}
		}

		for (auto const& pl : playlists) {
			pl->clear_changes ();
			pl->clear_owned_changes ();
			if (split) {
				pl->split (pos);
			}
			pl->shift (pos, distance, false);
			std::vector<PBD::Command*> cmds;
			pl->rdiff (cmds);
			sess->add_commands (cmds);
			sess->add_command (new PBD::StatefulDiffCommand (pl));
		}

		if (move_automation) {
			for (auto const& r : routes) {
				r->shift (pos, distance);
			}
		}

		bool tempo_moved = false;
		if (move_tempo) {
			Temporal::TempoMap::WritableSharedPtr tmap (Temporal::TempoMap::write_copy ());
			XMLNode&                              before (tmap->get_state ());
			tmap->shift (pos, distance);
			XMLNode& after (tmap->get_state ());
			sess->add_command (new Temporal::TempoCommand ("insert time", &before, &after));
			Temporal::TempoMap::update (tmap);
			tempo_moved = true;
		}

		int markers_moved = 0;
		if (move_markers) {
			XMLNode&                       before (sess->locations ()->get_state ());
			ARDOUR::Locations::LocationList copy (sess->locations ()->list ());
			for (auto const& loc : copy) {
				if (loc->locked ()) {
					continue;
				}
				if (loc->start () >= pos) {
					if (!loc->is_mark ()) {
						loc->set_end (loc->end () + distance, false);
					}
					loc->set_start (loc->start () + distance, false);
					++markers_moved;
				}
			}
			if (markers_moved > 0) {
				XMLNode& after (sess->locations ()->get_state ());
				sess->add_command (new MementoCommand<ARDOUR::Locations> (*sess->locations (), &before, &after));
			} else {
				delete &before;
			}
		}

		sess->commit_reversible_command ();

		std::ostringstream st;
		st << "{\"atSample\":" << start_sample << ",\"lengthSamples\":" << len_samples
		   << ",\"tracksAffected\":" << routes.size () << ",\"playlistsAffected\":" << playlists.size ()
		   << ",\"markersMoved\":" << markers_moved << ",\"tempoMoved\":" << (tempo_moved ? "true" : "false")
		   << ",\"automationMoved\":" << (move_automation ? "true" : "false") << ",\"split\":" << (split ? "true" : "false")
		   << ",\"undoable\":true}";
		return hx_result (id, string_compose ("Inserted %1 samples at sample %2 (%3 tracks, %4 markers moved); one undo step", len_samples, start_sample, routes.size (), markers_moved), st.str ());
	});
}

static std::string
hx_session_delete_time (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, { "start", "end", "start_sample", "end_sample", "start_bar", "end_bar", "tracks", "move_markers", "move_tempo", "move_automation", "split" }, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	std::optional<double> start_s, end_s, start_bar, end_bar;
	if (!hx_arg_number (root, { "start", "start_sample" }, start_s) || !hx_arg_number (root, { "end", "end_sample" }, end_s) ||
	    !hx_arg_number (root, { "start_bar" }, start_bar) || !hx_arg_number (root, { "end_bar" }, end_bar)) {
		return jsonrpc_error (id, -32602, "start, end, start_bar and end_bar must be numbers");
	}
	if ((bool)start_s == (bool)start_bar) {
		return jsonrpc_error (id, -32602, "provide exactly one of start (or start_sample) or start_bar");
	}
	if ((bool)end_s == (bool)end_bar) {
		return jsonrpc_error (id, -32602, "provide exactly one of end (or end_sample) or end_bar");
	}
	if (start_s && (*start_s < 0 || std::floor (*start_s) != *start_s)) {
		return jsonrpc_error (id, -32602, "start must be a non-negative integer");
	}
	if (end_s && (*end_s <= 0 || std::floor (*end_s) != *end_s)) {
		return jsonrpc_error (id, -32602, "end must be a positive integer");
	}
	if (start_bar && (*start_bar < 1 || std::floor (*start_bar) != *start_bar || *start_bar > 100000)) {
		return jsonrpc_error (id, -32602, "start_bar must be a whole number from 1");
	}
	if (end_bar && (*end_bar < 1 || std::floor (*end_bar) != *end_bar || *end_bar > 100000)) {
		return jsonrpc_error (id, -32602, "end_bar must be a whole number from 1");
	}

	const bool move_markers    = hx_arg_bool (root, { "move_markers" }, true);
	const bool move_tempo      = hx_arg_bool (root, { "move_tempo" }, true);
	const bool move_automation = hx_arg_bool (root, { "move_automation" }, true);
	const bool split           = hx_arg_bool (root, { "split" }, true);

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 15000, [sess, &root, id, start_s, end_s, start_bar, end_bar, move_markers, move_tempo, move_automation, split] () -> std::string {
		std::vector<std::shared_ptr<ARDOUR::Route>> routes;
		std::string                                 err;
		if (!hx_time_resolve_tracks (*sess, root, routes, err)) {
			return jsonrpc_error (id, -32602, err);
		}

		Temporal::TempoMap::SharedPtr tm           = Temporal::TempoMap::fetch ();
		ARDOUR::samplepos_t           start_sample = start_bar ? tm->sample_at (Temporal::BBT_Argument ((int)*start_bar, 1, 0)) : (ARDOUR::samplepos_t)std::llround (*start_s);
		ARDOUR::samplepos_t           end_sample   = end_bar ? tm->sample_at (Temporal::BBT_Argument ((int)*end_bar, 1, 0)) : (ARDOUR::samplepos_t)std::llround (*end_s);
		if (end_sample <= start_sample) {
			return jsonrpc_error (id, -32602, "end must be greater than start");
		}

		const ARDOUR::samplecnt_t len_samples = end_sample - start_sample;
		const Temporal::timepos_t pos (start_sample);
		const Temporal::timecnt_t duration (len_samples, pos);

		sess->begin_reversible_command ("delete time");

		std::set<std::shared_ptr<ARDOUR::Playlist>> playlists;
		for (auto const& r : routes) {
			std::shared_ptr<ARDOUR::Track> trk = std::dynamic_pointer_cast<ARDOUR::Track> (r);
			if (trk && trk->playlist ()) {
				playlists.insert (trk->playlist ());
			}
		}

		for (auto const& pl : playlists) {
			XMLNode& before = pl->get_state ();
			if (split) {
				std::list<ARDOUR::TimelineRange> rl;
				rl.push_back (ARDOUR::TimelineRange (pos, pos + duration, 0));
				pl->cut (rl);
				pl->shift (pos, -duration, true);
			} else {
				pl->shift (pos, -duration, false);
			}
			XMLNode& after = pl->get_state ();
			sess->add_command (new MementoCommand<ARDOUR::Playlist> (*pl, &before, &after));
		}

		if (move_automation) {
			for (auto const& r : routes) {
				r->shift (pos, -duration);
			}
		}

		int markers_moved   = 0;
		int markers_removed = 0;
		if (move_markers) {
			XMLNode&                        before (sess->locations ()->get_state ());
			ARDOUR::Locations::LocationList copy (sess->locations ()->list ());
			std::list<ARDOUR::Location*>    kill_list;
			bool                            changed = false;

			for (auto const& loc : copy) {
				if (loc->locked ()) {
					continue;
				}
				if (!loc->is_mark ()) {
					if (loc->start () >= pos && loc->end () < pos + duration) {
						kill_list.push_back (loc);
						++markers_removed;
						changed = true;
					} else {
						bool loc_moved = false;
						if (loc->start () >= pos && loc->start () < pos + duration) {
							loc->set_start (pos, false);
							loc_moved = true;
						} else if (loc->start () >= pos + duration) {
							loc->set_start (loc->start ().earlier (duration), false);
							loc_moved = true;
						}
						if (loc->end () >= pos && loc->end () < pos + duration) {
							loc->set_end (pos, false);
							loc_moved = true;
						} else if (loc->end () >= pos + duration) {
							loc->set_end (loc->end ().earlier (duration), false);
							loc_moved = true;
						}
						if (loc_moved) {
							++markers_moved;
							changed = true;
						}
					}
				} else if (loc->start () >= pos && loc->start () < pos + duration) {
					kill_list.push_back (loc);
					++markers_removed;
					changed = true;
				} else if (loc->start () >= pos) {
					loc->set_start (loc->start ().earlier (duration), false);
					++markers_moved;
					changed = true;
				}
			}

			for (auto* loc : kill_list) {
				sess->locations ()->remove (loc);
			}

			if (changed) {
				XMLNode& after (sess->locations ()->get_state ());
				sess->add_command (new MementoCommand<ARDOUR::Locations> (*sess->locations (), &before, &after));
			} else {
				delete &before;
			}
		}

		bool tempo_moved = false;
		if (move_tempo) {
			Temporal::TempoMap::WritableSharedPtr tmap (Temporal::TempoMap::write_copy ());
			XMLNode&                              before (tmap->get_state ());
			if (tmap->remove_time (pos, duration)) {
				XMLNode& after (tmap->get_state ());
				sess->add_command (new Temporal::TempoCommand ("delete time", &before, &after));
				Temporal::TempoMap::update (tmap);
				tempo_moved = true;
			} else {
				delete &before;
				Temporal::TempoMap::abort_update ();
				Temporal::TempoMap::fetch ();
			}
		}

		sess->commit_reversible_command ();

		std::ostringstream st;
		st << "{\"startSample\":" << start_sample << ",\"endSample\":" << end_sample << ",\"lengthSamples\":" << len_samples
		   << ",\"tracksAffected\":" << routes.size () << ",\"playlistsAffected\":" << playlists.size ()
		   << ",\"markersMoved\":" << markers_moved << ",\"markersRemoved\":" << markers_removed
		   << ",\"tempoMoved\":" << (tempo_moved ? "true" : "false")
		   << ",\"automationMoved\":" << (move_automation ? "true" : "false") << ",\"split\":" << (split ? "true" : "false")
		   << ",\"undoable\":true}";
		return hx_result (id, string_compose ("Deleted %1 samples from sample %2 to %3 (%4 tracks, %5 markers moved, %6 removed); one undo step", len_samples, start_sample, end_sample, routes.size (), markers_moved, markers_removed), st.str ());
	});
}

static bool
dispatch_hx_time_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "session/insert_time") {
		response = hx_guarded (id, [&] () { return hx_session_insert_time (session, loop, root, id); });
	} else if (tool_name == "session/delete_time") {
		response = hx_guarded (id, [&] () { return hx_session_delete_time (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix time ---- */

/* ==== Hypnomix presets: plugin_list_presets, plugin_load_preset, plugin_save_preset. One block with its own
 * dispatcher (dispatch_hx_presets_tool_call). Uses ARDOUR::Plugin's preset API (get_presets, preset_by_uri,
 * preset_by_label, save_preset) and PluginInsert::load_preset as the GUI's plugin_ui does. Preset loads are not
 * recorded as undo steps by the engine. ==== */

static std::shared_ptr<ARDOUR::PluginInsert>
hx_find_plugin_insert (const std::shared_ptr<ARDOUR::Route>& route, const std::string& processor_id, std::string& err)
{
	std::shared_ptr<ARDOUR::Processor> by_id;
	route->foreach_processor ([&] (std::weak_ptr<ARDOUR::Processor> wp) {
		if (by_id) {
			return;
		}
		std::shared_ptr<ARDOUR::Processor> p = wp.lock ();
		if (p && p->id ().to_s () == processor_id) {
			by_id = p;
		}
	});

	if (by_id) {
		std::shared_ptr<ARDOUR::PluginInsert> ins = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (by_id);
		if (!ins) {
			err = "Processor is not a plug-in: " + processor_id;
		}
		return ins;
	}

	bool all_digits = !processor_id.empty ();
	for (char c : processor_id) {
		if (c < '0' || c > '9') {
			all_digits = false;
			break;
		}
	}
	if (all_digits) {
		try {
			unsigned long idx = std::stoul (processor_id);
			if (idx <= 1024) {
				std::shared_ptr<ARDOUR::Processor> p = route->nth_plugin ((uint32_t)idx);
				if (p) {
					std::shared_ptr<ARDOUR::PluginInsert> ins = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (p);
					if (ins) {
						return ins;
					}
				}
			}
		} catch (...) {
		}
	}

	err = "Plug-in processor not found: " + processor_id;
	return std::shared_ptr<ARDOUR::PluginInsert> ();
}

static std::string
hx_preset_record_json (const ARDOUR::Plugin::PresetRecord& pr, bool is_loaded)
{
	std::ostringstream ss;
	ss << "{\"name\":\"" << json_escape (pr.label) << "\""
	   << ",\"uri\":\"" << json_escape (pr.uri) << "\""
	   << ",\"id\":\"" << json_escape (pr.uri) << "\""
	   << ",\"user\":" << (pr.user ? "true" : "false")
	   << ",\"kind\":\"" << (pr.user ? "user" : "factory") << "\""
	   << ",\"loaded\":" << (is_loaded ? "true" : "false") << "}";
	return ss.str ();
}

static std::string
hx_plugin_list_presets (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, {"track_id", "processor_id"}, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string track_id     = root.get<std::string> ("params.arguments.track_id", "");
	const std::string processor_id = root.get<std::string> ("params.arguments.processor_id", "");
	if (track_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	if (processor_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing processor_id");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, id, track_id, processor_id] () -> std::string {
		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, track_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track or bus not found: " + track_id);
		}
		std::string                           err;
		std::shared_ptr<ARDOUR::PluginInsert> ins = hx_find_plugin_insert (route, processor_id, err);
		if (!ins) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::Plugin> plugin = ins->plugin (0);
		if (!plugin) {
			return jsonrpc_error (id, -32000, "Plug-in instance unavailable");
		}

		const std::vector<ARDOUR::Plugin::PresetRecord> presets  = plugin->get_presets ();
		const ARDOUR::Plugin::PresetRecord              last     = plugin->last_preset ();
		const bool                                      modified = plugin->parameter_changed_since_last_preset ();
		const bool                                      has_last = !last.uri.empty () || !last.label.empty ();

		std::ostringstream ss;
		ss << "{\"trackId\":\"" << json_escape (route->id ().to_s ()) << "\""
		   << ",\"processorId\":\"" << json_escape (ins->id ().to_s ()) << "\""
		   << ",\"pluginName\":\"" << json_escape (ins->name ()) << "\""
		   << ",\"count\":" << presets.size () << ",\"loaded\":";
		if (has_last) {
			ss << "{\"name\":\"" << json_escape (last.label) << "\""
			   << ",\"uri\":\"" << json_escape (last.uri) << "\""
			   << ",\"id\":\"" << json_escape (last.uri) << "\""
			   << ",\"user\":" << (last.user ? "true" : "false")
			   << ",\"kind\":\"" << (last.user ? "user" : "factory") << "\""
			   << ",\"modified\":" << (modified ? "true" : "false") << "}";
		} else {
			ss << "null";
		}
		ss << ",\"presets\":[";
		bool first = true;
		for (const ARDOUR::Plugin::PresetRecord& pr : presets) {
			const bool is_loaded = has_last && ((!last.uri.empty () && pr.uri == last.uri) || (last.uri.empty () && pr.label == last.label));
			ss << (first ? "" : ",") << hx_preset_record_json (pr, is_loaded);
			first = false;
		}
		ss << "]}";
		return hx_result (id, string_compose ("%1 presets for %2", presets.size (), ins->name ()), ss.str ());
	});
}

static std::string
hx_plugin_load_preset (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, {"track_id", "processor_id", "preset"}, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string track_id     = root.get<std::string> ("params.arguments.track_id", "");
	const std::string processor_id = root.get<std::string> ("params.arguments.processor_id", "");
	const std::string preset_arg   = root.get<std::string> ("params.arguments.preset", "");
	if (track_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	if (processor_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing processor_id");
	}
	if (preset_arg.empty ()) {
		return jsonrpc_error (id, -32602, "Missing preset");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, id, track_id, processor_id, preset_arg] () -> std::string {
		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, track_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track or bus not found: " + track_id);
		}
		std::string                           err;
		std::shared_ptr<ARDOUR::PluginInsert> ins = hx_find_plugin_insert (route, processor_id, err);
		if (!ins) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::Plugin> plugin = ins->plugin (0);
		if (!plugin) {
			return jsonrpc_error (id, -32000, "Plug-in instance unavailable");
		}

		const ARDOUR::Plugin::PresetRecord* found = plugin->preset_by_uri (preset_arg);
		if (!found) {
			found = plugin->preset_by_label (preset_arg);
		}
		if (!found) {
			return jsonrpc_error (id, -32602, "Preset not found: " + preset_arg);
		}

		const ARDOUR::Plugin::PresetRecord target = *found;
		if (!ins->load_preset (target)) {
			return jsonrpc_error (id, -32000, "Failed to load preset: " + target.label);
		}

		std::ostringstream ss;
		ss << "{\"loaded\":true"
		   << ",\"trackId\":\"" << json_escape (route->id ().to_s ()) << "\""
		   << ",\"processorId\":\"" << json_escape (ins->id ().to_s ()) << "\""
		   << ",\"pluginName\":\"" << json_escape (ins->name ()) << "\""
		   << ",\"name\":\"" << json_escape (target.label) << "\""
		   << ",\"uri\":\"" << json_escape (target.uri) << "\""
		   << ",\"id\":\"" << json_escape (target.uri) << "\""
		   << ",\"user\":" << (target.user ? "true" : "false")
		   << ",\"kind\":\"" << (target.user ? "user" : "factory") << "\""
		   << ",\"undoable\":false}";
		return hx_result (id, string_compose ("Loaded preset \"%1\" on %2 (not recorded as an undo step)", target.label, ins->name ()), ss.str ());
	});
}

static std::string
hx_plugin_save_preset (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::string bad;
	if (hx2_unknown_args (root, {"track_id", "processor_id", "name", "overwrite"}, bad)) {
		return jsonrpc_error (id, -32602, "Unknown argument: " + bad);
	}
	const std::string track_id     = root.get<std::string> ("params.arguments.track_id", "");
	const std::string processor_id = root.get<std::string> ("params.arguments.processor_id", "");
	const std::string name         = root.get<std::string> ("params.arguments.name", "");
	const bool        overwrite    = root.get<bool> ("params.arguments.overwrite", false);
	if (track_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track_id");
	}
	if (processor_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing processor_id");
	}
	if (name.empty ()) {
		return jsonrpc_error (id, -32602, "Missing preset name");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, id, track_id, processor_id, name, overwrite] () -> std::string {
		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, track_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Track or bus not found: " + track_id);
		}
		std::string                           err;
		std::shared_ptr<ARDOUR::PluginInsert> ins = hx_find_plugin_insert (route, processor_id, err);
		if (!ins) {
			return jsonrpc_error (id, -32602, err);
		}
		std::shared_ptr<ARDOUR::Plugin> plugin = ins->plugin (0);
		if (!plugin) {
			return jsonrpc_error (id, -32000, "Plug-in instance unavailable");
		}

		const ARDOUR::Plugin::PresetRecord* existing    = plugin->preset_by_label (name);
		const bool                          existed     = (existing != 0);
		if (existing) {
			if (!existing->user) {
				return jsonrpc_error (id, -32602, "Cannot overwrite factory preset: " + name);
			}
			if (!overwrite) {
				return jsonrpc_error (id, -32602, "Preset already exists (pass overwrite=true to replace): " + name);
			}
		}

		const ARDOUR::Plugin::PresetRecord saved = plugin->save_preset (name);
		if (saved.uri.empty ()) {
			return jsonrpc_error (id, -32000, "Failed to save preset (plug-in may not support saving presets): " + name);
		}
		plugin->Plugin::load_preset (saved);

		std::ostringstream ss;
		ss << "{\"saved\":true"
		   << ",\"overwritten\":" << (existed ? "true" : "false")
		   << ",\"trackId\":\"" << json_escape (route->id ().to_s ()) << "\""
		   << ",\"processorId\":\"" << json_escape (ins->id ().to_s ()) << "\""
		   << ",\"pluginName\":\"" << json_escape (ins->name ()) << "\""
		   << ",\"name\":\"" << json_escape (saved.label) << "\""
		   << ",\"uri\":\"" << json_escape (saved.uri) << "\""
		   << ",\"id\":\"" << json_escape (saved.uri) << "\""
		   << ",\"user\":true"
		   << ",\"kind\":\"user\"}";
		return hx_result (id, string_compose ("Saved user preset \"%1\" for %2", saved.label, ins->name ()), ss.str ());
	});
}

static bool
dispatch_hx_presets_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "plugin/list_presets") {
		response = hx_guarded (id, [&] () { return hx_plugin_list_presets (session, loop, root, id); });
	} else if (tool_name == "plugin/load_preset") {
		response = hx_guarded (id, [&] () { return hx_plugin_load_preset (session, loop, root, id); });
	} else if (tool_name == "plugin/save_preset") {
		response = hx_guarded (id, [&] () { return hx_plugin_save_preset (session, loop, root, id); });
	} else {
		return false;
	}
	return true;
}

/* ---- end of Hypnomix presets ---- */


} // namespace

MCPHttpServer::MCPHttpServer (ARDOUR::Session& session, uint16_t port, int debug_level, PBD::EventLoop* event_loop)
	: _session (session)
	, _port (port)
	, _debug_level (clamp_debug_level (debug_level))
	, _event_loop (event_loop)
	, _context (0)
	, _running (false)
{
	hx_plugin_editor_set_event_loop (event_loop);
	memset (_protocols, 0, sizeof (_protocols));
	memset (&_info, 0, sizeof (_info));
}

static bool
hx_resolve_plugin_insert_for_editor (
    ARDOUR::Session&                      session,
    const pt::ptree&                      root,
    std::shared_ptr<ARDOUR::Route>&       route_out,
    std::shared_ptr<ARDOUR::PluginInsert>& insert_out,
    std::string&                          err_out)
{
	std::string track_id = root.get<std::string> ("params.arguments.track", "");
	if (track_id.empty ()) {
		track_id = root.get<std::string> ("params.arguments.id", "");
	}
	if (track_id.empty ()) {
		track_id = root.get<std::string> ("params.arguments.track_id", "");
	}
	if (track_id.empty ()) {
		err_out = "Missing track id";
		return false;
	}
	route_out = route_by_mcp_id (session, track_id);
	if (!route_out) {
		err_out = "Track not found";
		return false;
	}

	std::optional<int64_t> idx_opt = get_optional_std<int64_t> (root, "params.arguments.plugin");
	if (!idx_opt) {
		idx_opt = get_optional_std<int64_t> (root, "params.arguments.index");
	}
	if (!idx_opt) {
		idx_opt = get_optional_std<int64_t> (root, "params.arguments.pluginIndex");
	}
	std::string proc_id = root.get<std::string> ("params.arguments.processor_id", "");

	if (idx_opt) {
		if (*idx_opt < 0) {
			err_out = "Invalid plugin index";
			return false;
		}
		std::shared_ptr<ARDOUR::Processor> proc = route_out->nth_plugin ((uint32_t)*idx_opt);
		insert_out = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
		if (!insert_out) {
			err_out = "Plug-in not found at index";
			return false;
		}
		return true;
	}
	if (!proc_id.empty ()) {
		for (uint32_t i = 0;; ++i) {
			std::shared_ptr<ARDOUR::Processor> proc = route_out->nth_plugin (i);
			if (!proc) {
				break;
			}
			if (proc->id ().to_s () == proc_id) {
				insert_out = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
				if (insert_out) {
					return true;
				}
			}
		}
		err_out = "Plug-in not found";
		return false;
	}
	err_out = "Missing plugin index";
	return false;
}

static std::string
hx_plugin_editor_tool_open (ARDOUR::Session& session, PBD::EventLoop* event_loop, const pt::ptree& root, const std::string& id)
{
	std::shared_ptr<ARDOUR::Route>        route;
	std::shared_ptr<ARDOUR::PluginInsert> insert;
	std::string                           resolve_err;
	if (!hx_resolve_plugin_insert_for_editor (session, root, route, insert, resolve_err)) {
		return jsonrpc_error (id, -32602, resolve_err);
	}
	if (!event_loop) {
		/* AppKit windows must only be touched on the main thread: never fall back to this one. */
		return jsonrpc_error (id, -32000, "the plug-in window could not be handled on the main thread");
	}
	const std::string title = route->name () + " - " + insert->name ();
	/* hx_run_on_ui gives up after the timeout or when stop () is joining this thread, so a request in flight
	 * at session close cannot deadlock the join; the editor code itself refuses to run off the main thread. */
	return hx_run_on_ui (event_loop, id, 15000, [insert, title, id] () -> std::string {
		HxPluginEditorState st;
		std::string         err;
		if (!hx_plugin_editor_open (insert, title, st, err)) {
			return jsonrpc_error (id, -32000, err.empty () ? "this plug-in has no window; use its controls" : err);
		}
		std::ostringstream res;
		res << "{\"ok\":true"
		    << ",\"open\":" << (st.open ? "true" : "false")
		    << ",\"title\":\"" << json_escape (st.title) << "\""
		    << ",\"width\":" << st.width
		    << ",\"height\":" << st.height
		    << "}";
		return hx_result (id, "Plug-in editor opened", res.str ());
	});
}

static std::string
hx_plugin_editor_tool_close (ARDOUR::Session& session, PBD::EventLoop* event_loop, const pt::ptree& root, const std::string& id)
{
	std::shared_ptr<ARDOUR::Route>        route;
	std::shared_ptr<ARDOUR::PluginInsert> insert;
	std::string                           resolve_err;
	if (!hx_resolve_plugin_insert_for_editor (session, root, route, insert, resolve_err)) {
		return jsonrpc_error (id, -32602, resolve_err);
	}
	if (!event_loop) {
		/* AppKit windows must only be touched on the main thread: never fall back to this one. */
		return jsonrpc_error (id, -32000, "the plug-in window could not be handled on the main thread");
	}
	return hx_run_on_ui (event_loop, id, 15000, [insert, id] () -> std::string {
		const bool         closed = hx_plugin_editor_close (insert);
		std::ostringstream res;
		res << "{\"ok\":true,\"open\":false,\"closed\":" << (closed ? "true" : "false") << "}";
		return hx_result (id, "Plug-in editor closed", res.str ());
	});
}

static std::string
hx_plugin_editor_tool_state (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	std::shared_ptr<ARDOUR::Route>        route;
	std::shared_ptr<ARDOUR::PluginInsert> insert;
	std::string                           resolve_err;
	if (!hx_resolve_plugin_insert_for_editor (session, root, route, insert, resolve_err)) {
		return jsonrpc_error (id, -32602, resolve_err);
	}
	HxPluginEditorState st = hx_plugin_editor_state (insert);
	std::ostringstream  res;
	res << "{\"ok\":true"
	    << ",\"open\":" << (st.open ? "true" : "false")
	    << ",\"title\":\"" << json_escape (st.title) << "\""
	    << ",\"width\":" << st.width
	    << ",\"height\":" << st.height
	    << "}";
	return hx_result (id, "Plug-in editor state", res.str ());
}

static bool
dispatch_hx_plugin_editor_tool_call (ARDOUR::Session& session, PBD::EventLoop* event_loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "plugin/editor_open") {
		response = hx_guarded (id, [&] () { return hx_plugin_editor_tool_open (session, event_loop, root, id); });
	} else if (tool_name == "plugin/editor_close") {
		response = hx_guarded (id, [&] () { return hx_plugin_editor_tool_close (session, event_loop, root, id); });
	} else if (tool_name == "plugin/editor_state") {
		response = hx_guarded (id, [&] () { return hx_plugin_editor_tool_state (session, root, id); });
	} else {
		return false;
	}
	return true;
}

MCPHttpServer::~MCPHttpServer ()
{
	stop ();
	hx_plugin_editor_close_all ();
	hx_plugin_editor_set_event_loop (nullptr);
}

int
MCPHttpServer::start ()
{
	if (_context) {
		return 0;
	}

	_protocols[0].name                  = "mcp-http";
	_protocols[0].callback              = MCPHttpServer::lws_callback;
	_protocols[0].per_session_data_size = 0;
	_protocols[0].rx_buffer_size        = 0;
	_protocols[0].id                    = 0;
	_protocols[0].user                  = 0;
#if LWS_LIBRARY_VERSION_MAJOR >= 3
	_protocols[0].tx_packet_size = 0;
#endif

	_info.port      = _port;
	_info.iface     = "127.0.0.1"; /* Hypnomix: loopback only, never the LAN (the surface has no auth) */
	_info.protocols = _protocols;
	_info.gid       = -1;
	_info.uid       = -1;
	_info.user      = this;

	_context = lws_create_context (&_info);
	if (!_context) {
		PBD::error << "MCPHttp: could not create libwebsockets context" << endmsg;
		return -1;
	}

	_running        = true;
	_service_thread = std::thread (&MCPHttpServer::run, this);

	ArdourSurface::hx_meters_start (_session); /* Hypnomix: the meter stream (its own port and threads) */

	return 0;
}

int
MCPHttpServer::stop ()
{
	if (!_context) {
		return 0;
	}

	ArdourSurface::hx_meters_stop (); /* Hypnomix: the meter stream first (it reads the session) */
	hxm_detach_all ();                /* Hypnomix: no monitor tap outlives the surface */

	_running = false;
	hx_stopping.store (true); /* Hypnomix: service-thread waits on this (UI) thread give up */
	lws_cancel_service (_context);

	if (_service_thread.joinable ()) {
		_service_thread.join ();
	}
	hx_export_forget ();
	hx_stopping.store (false);

	lws_context_destroy (_context);
	_context = 0;
	_clients.clear ();

	return 0;
}

void
MCPHttpServer::set_debug_level (int level)
{
	_debug_level.store (clamp_debug_level (level));
}

int
MCPHttpServer::debug_level () const
{
	return _debug_level.load ();
}

void
MCPHttpServer::run ()
{
	if (_event_loop) {
		PBD::EventLoop::set_event_loop_for_thread (_event_loop);
	}

	PBD::notify_event_loops_about_thread_creation (pthread_self (), "MCPHttp", 2048);

	/* Session transport requests allocate SessionEvent objects from a per-thread pool. */
	ARDOUR::SessionEvent::create_per_thread_pool ("MCPHttp events", 256);
	Temporal::TempoMap::fetch ();

	while (_running) {
		lws_service (_context, 100);
		hx_export_tick (_event_loop); /* Hypnomix: finish a bounce once the engine is done */
	}
}

MCPHttpServer::ClientContext&
MCPHttpServer::client (struct lws* wsi)
{
	ClientMap::iterator it = _clients.find (wsi);
	if (it == _clients.end ()) {
		ClientContext ctx;
		ctx.mcp_post      = false;
		ctx.have_response = false;
		it                = _clients.emplace (wsi, ctx).first;
	}

	return it->second;
}

void
MCPHttpServer::erase_client (struct lws* wsi)
{
	ClientMap::iterator it = _clients.find (wsi);
	if (it != _clients.end ()) {
		_clients.erase (it);
	}
}

int
MCPHttpServer::handle_http (struct lws* wsi, ClientContext& ctx)
{
	ctx.mcp_post      = false;
	ctx.have_response = false;
	ctx.request_body.clear ();
	ctx.response_body.clear ();

	char        uri[1024];
	std::string path;

	if (lws_hdr_copy (wsi, uri, sizeof (uri), WSI_TOKEN_GET_URI) > 0) {
		path = uri;

		/* HTTP-only MCP endpoint: POST /mcp */
		if (path == "/mcp") {
			return send_http_status (wsi, 405);
		}

		return send_http_status (wsi, 404);
	}

	if (lws_hdr_copy (wsi, uri, sizeof (uri), WSI_TOKEN_POST_URI) > 0) {
		path = uri;

		if (path == "/mcp") {
			/* Hypnomix: the server is on by default, so a web page in the person's browser must not be
			 * able to drive the DAW. Requests with no Origin (local tools, proxies) or a local one pass. */
			char origin[256];
			if (lws_hdr_copy (wsi, origin, sizeof (origin), WSI_TOKEN_ORIGIN) > 0) {
				std::string o (origin);
				bool local = false;
				for (const char* ok : { "http://127.0.0.1", "http://localhost", "http://[::1]" }) {
					std::string p (ok);
					if (o == p || (o.compare (0, p.size (), p) == 0 && o.size () > p.size () && o[p.size ()] == ':')) {
						local = true;
					}
				}
				if (!local) {
					PBD::warning << "MCPHttp: refused a request from origin " << o << endmsg;
					return send_http_status (wsi, 403);
				}
			}
			ctx.mcp_post = true;
			return 0;
		}

		return send_http_status (wsi, 404);
	}

	return send_http_status (wsi, 400);
}

int
MCPHttpServer::handle_http_body (struct lws* /*wsi*/, ClientContext& ctx, void* in, size_t len)
{
	if (!ctx.mcp_post) {
		return 0;
	}

	ctx.request_body.append (static_cast<char*> (in), len);
	return 0;
}

int
MCPHttpServer::handle_http_body_completion (struct lws* wsi, ClientContext& ctx)
{
	if (!ctx.mcp_post) {
		return send_http_status (wsi, 400);
	}

	try {
		g_hx_vkbd_conn = wsi;
		ctx.response_body = dispatch_jsonrpc (ctx.request_body);
		g_hx_vkbd_conn = 0;
	} catch (std::exception const& e) {
		g_hx_vkbd_conn = 0;

		/* Hypnomix: a tool call missing a required argument threw out of the service thread */
		ctx.response_body = jsonrpc_error ("null", -32602, std::string ("Invalid params: ") + e.what ());
	} catch (...) {
		ctx.response_body = jsonrpc_error ("null", -32603, "Internal error");
	}

	if (ctx.response_body.empty ()) {
		return send_http_status (wsi, 202);
	}

	ctx.have_response = true;
	ctx.sent          = 0;

	if (send_json_headers (wsi, ctx.response_body.size ())) {
		return 1;
	}

	lws_callback_on_writable (wsi);
	return 0;
}

/* Hypnomix control truth: refuse direct writes when a control is following its automation lane. */
static std::string
hx_control_automation_block_error (
    ARDOUR::Session&                                  session,
    const std::shared_ptr<ARDOUR::AutomationControl>& ctl,
    const std::string&                                control_label,
    const std::string&                                id)
{
	if (!ctl) {
		return std::string ();
	}
	const ARDOUR::AutoState state = ctl->automation_state ();
	if (state != ARDOUR::Play) {
		return std::string ();
	}
	std::string msg = control_label + " is following its automation (" + hx_auto_state_name (state) +
	                  "): set the automation lane to manual, or write automation instead.";
	return jsonrpc_error (id, -32010, msg);
}


int
MCPHttpServer::handle_http_writeable (struct lws* wsi, ClientContext& ctx)
{
	if (ctx.have_response) {
		return write_json_response (wsi, ctx);
	}

	return 0;
}

int
MCPHttpServer::send_http_status (struct lws* wsi, unsigned int status)
{
	lws_return_http_status (wsi, status, 0);
	return -1;
}

int
MCPHttpServer::send_json_headers (struct lws* wsi, size_t content_length)
{
	unsigned char  out_buf[1024];
	unsigned char* start = out_buf;
	unsigned char* p     = start;
	unsigned char* end   = &out_buf[sizeof (out_buf) - 1];

#if LWS_LIBRARY_VERSION_MAJOR >= 3
	if (lws_add_http_common_headers (wsi, 200, "application/json", (lws_filepos_t)content_length, &p, end) || lws_add_http_header_by_token (wsi, WSI_TOKEN_HTTP_CACHE_CONTROL, reinterpret_cast<const unsigned char*> ("no-store"), 8, &p, end) || lws_finalize_write_http_header (wsi, start, &p, end)) {
		return 1;
	}
#else
	if (lws_add_http_header_status (wsi, 200, &p, end) || lws_add_http_header_by_token (wsi, WSI_TOKEN_HTTP_CONTENT_TYPE, reinterpret_cast<const unsigned char*> ("application/json"), 16, &p, end) || lws_add_http_header_by_token (wsi, WSI_TOKEN_CONNECTION, reinterpret_cast<const unsigned char*> ("close"), 5, &p, end) || lws_add_http_header_by_token (wsi, WSI_TOKEN_HTTP_CACHE_CONTROL, reinterpret_cast<const unsigned char*> ("no-store"), 8, &p, end) || lws_finalize_http_header (wsi, &p, end)) {
		return 1;
	}

	int len = p - start;
	if (lws_write (wsi, start, len, LWS_WRITE_HTTP_HEADERS) != len) {
		return 1;
	}
#endif

	return 0;
}

int
MCPHttpServer::write_json_response (struct lws* wsi, ClientContext& ctx)
{
	/* Hypnomix: write the reply in chunks, one per writable callback, each with the LWS_PRE headroom lws
	 * needs, the last one marked final. One lws_write of the whole body (as before) was cut short for big
	 * replies (peaks, long region lists) or when several came at once, and the client got broken JSON. */
	static const size_t chunk = 16384;

	if (lws_partial_buffered (wsi)) {
		lws_callback_on_writable (wsi);
		return 0;
	}

	const size_t total = ctx.response_body.size ();
	const size_t n     = std::min (chunk, total - ctx.sent);
	const bool   last  = ctx.sent + n >= total;

	if (n > 0) {
		std::vector<unsigned char> buf (LWS_PRE + n);
		memcpy (buf.data () + LWS_PRE, ctx.response_body.data () + ctx.sent, n);
		if (lws_write (wsi, buf.data () + LWS_PRE, n, last ? LWS_WRITE_HTTP_FINAL : LWS_WRITE_HTTP) < (int)n) {
			return -1;
		}
		ctx.sent += n;
	}

	if (!last) {
		lws_callback_on_writable (wsi);
		return 0;
	}

	ctx.have_response = false;
	ctx.mcp_post      = false;
	ctx.sent          = 0;
	ctx.request_body.clear ();
	ctx.response_body.clear ();

	if (lws_http_transaction_completed (wsi)) {
		return -1;
	}
	return 0;
}

static std::string
handle_track_get_info_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string route_id = root.get<std::string> ("params.arguments.id", "");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track id");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}

	std::string structured = track_info_json (route);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Route info\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_track_get_regions_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string route_id       = root.get<std::string> ("params.arguments.id", "");
	const bool        include_hidden = root.get<bool> ("params.arguments.includeHidden", false);

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track id");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}

	const std::shared_ptr<ARDOUR::Track> track = std::dynamic_pointer_cast<ARDOUR::Track> (route);
	if (!track) {
		return jsonrpc_error (id, -32602, "Route is not a track");
	}

	const std::shared_ptr<ARDOUR::Playlist> playlist = track->playlist ();
	if (!playlist) {
		return jsonrpc_error (id, -32000, "Track has no playlist");
	}

	const std::string  regions = playlist_regions_json (playlist, include_hidden);
	std::ostringstream structured;
	structured << "{\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
	           << ",\"name\":\"" << json_escape (route->name ()) << "\""
	           << ",\"type\":\"" << json_escape (route_type_string (route)) << "\""
	           << ",\"playlistId\":\"" << json_escape (playlist->id ().to_s ()) << "\""
	           << ",\"includeHidden\":" << (include_hidden ? "true" : "false")
	           << ",\"regions\":" << regions
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Track regions listed\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_track_get_fader_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string route_id = root.get<std::string> ("params.arguments.id", "");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track id");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}

	std::shared_ptr<ARDOUR::AutomationControl> gain = route->gain_control ();
	if (!gain) {
		return jsonrpc_error (id, -32602, "Track has no gain control");
	}

	std::string structured = track_fader_json (route);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Track fader state\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_track_select_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string route_id = root.get<std::string> ("params.arguments.id", "");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing route id");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}

	/* Match OSC /strip/select behavior: set global stripable selection. */
	session.selection ().select_stripable_and_maybe_group (route, ARDOUR::SelectionSet);

	std::string structured = track_info_json (route);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Route selected\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_track_rename_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string route_id       = root.get<std::string> ("params.arguments.id", "");
	const std::string requested_name = root.get<std::string> ("params.arguments.newName", "");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing route id");
	}
	if (requested_name.empty ()) {
		return jsonrpc_error (id, -32602, "Missing newName");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}

	const std::string old_name = route->name ();
	if (!route->set_name (requested_name)) {
		return jsonrpc_error (id, -32000, "Failed to rename route");
	}

	std::ostringstream structured;
	structured << "{\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
	           << ",\"oldName\":\"" << json_escape (old_name) << "\""
	           << ",\"newName\":\"" << json_escape (route->name ()) << "\""
	           << ",\"track\":" << track_info_json (route)
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Route renamed\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_track_set_mute_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string         route_id = root.get<std::string> ("params.arguments.id", "");
	const std::optional<bool> value    = get_optional_std<bool> (root, "params.arguments.value");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing route id");
	}
	if (!value) {
		return jsonrpc_error (id, -32602, "Missing boolean value");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}
	if (!route->mute_control ()) {
		return jsonrpc_error (id, -32602, "Route has no mute control");
	}

	if (std::string err = hx_control_automation_block_error (session, route->mute_control (), "Mute", id); !err.empty ()) {
		return err;
	}

	/* Match OSC mute logic. */
	hx_auto_touch_set_value (session, route->mute_control (), *value ? 1.0 : 0.0, PBD::Controllable::NoGroup);

	/* Route mute state can lag briefly across threads; echo the requested value on success. */
	std::ostringstream structured;
	structured << "{"
	           << "\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
	           << ",\"name\":\"" << json_escape (route->name ()) << "\""
	           << ",\"mute\":" << (*value ? "true" : "false")
	           << ",\"submitted\":true"
	           << "}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Route mute update submitted\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_track_set_solo_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string         route_id = root.get<std::string> ("params.arguments.id", "");
	const std::optional<bool> value    = get_optional_std<bool> (root, "params.arguments.value");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing route id");
	}
	if (!value) {
		return jsonrpc_error (id, -32602, "Missing boolean value");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}
	if (!route->solo_control ()) {
		return jsonrpc_error (id, -32602, "Route has no solo control");
	}
	if (route->is_master () || route->is_monitor ()) {
		return jsonrpc_error (id, -32602, "Solo is not supported for this route");
	}

	/* Match OSC solo logic: use Session::set_control for solo-state propagation. */
	session.set_control (route->solo_control (), *value ? 1.0 : 0.0, PBD::Controllable::NoGroup);

	/* Solo state can lag briefly across threads; echo the requested value on success. */
	std::ostringstream structured;
	structured << "{"
	           << "\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
	           << ",\"name\":\"" << json_escape (route->name ()) << "\""
	           << ",\"solo\":" << (*value ? "true" : "false")
	           << ",\"submitted\":true"
	           << "}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Route solo update submitted\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_track_set_rec_enable_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string         route_id = root.get<std::string> ("params.arguments.id", "");
	const std::optional<bool> value    = get_optional_std<bool> (root, "params.arguments.value");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track id");
	}
	if (!value) {
		return jsonrpc_error (id, -32602, "Missing boolean value");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	const std::shared_ptr<ARDOUR::Track> track = std::dynamic_pointer_cast<ARDOUR::Track> (route);
	if (!track) {
		return jsonrpc_error (id, -32602, "Track not found");
	}
	if (!track->rec_enable_control ()) {
		return jsonrpc_error (id, -32602, "Track has no record-enable control");
	}

	/* Match OSC recenable logic. */
	track->rec_enable_control ()->set_value (*value ? 1.0 : 0.0, PBD::Controllable::NoGroup);

	/* Record-enable state can lag briefly across threads; echo the requested value on success. */
	std::ostringstream structured;
	structured << "{"
	           << "\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
	           << ",\"name\":\"" << json_escape (route->name ()) << "\""
	           << ",\"recEnabled\":" << (*value ? "true" : "false")
	           << ",\"submitted\":true"
	           << "}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Track rec-enable update submitted\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_track_set_rec_safe_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string         route_id = root.get<std::string> ("params.arguments.id", "");
	const std::optional<bool> value    = get_optional_std<bool> (root, "params.arguments.value");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track id");
	}
	if (!value) {
		return jsonrpc_error (id, -32602, "Missing boolean value");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	const std::shared_ptr<ARDOUR::Track> track = std::dynamic_pointer_cast<ARDOUR::Track> (route);
	if (!track) {
		return jsonrpc_error (id, -32602, "Track not found");
	}
	if (!track->rec_safe_control ()) {
		return jsonrpc_error (id, -32602, "Track has no record-safe control");
	}

	/* Match OSC record_safe logic. */
	track->rec_safe_control ()->set_value (*value ? 1.0 : 0.0, PBD::Controllable::NoGroup);

	/* Record-safe state can lag briefly across threads; echo the requested value on success. */
	std::ostringstream structured;
	structured << "{"
	           << "\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
	           << ",\"name\":\"" << json_escape (route->name ()) << "\""
	           << ",\"recSafe\":" << (*value ? "true" : "false")
	           << ",\"submitted\":true"
	           << "}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Track rec-safe update submitted\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_track_set_pan_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string           route_id = root.get<std::string> ("params.arguments.id", "");
	const std::optional<double> position = get_optional_std<double> (root, "params.arguments.position");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing route id");
	}
	if (!position || !valid_fader_position (*position)) {
		return jsonrpc_error (id, -32602, "Invalid pan position (expected 0.0 to 1.0)");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}
	std::shared_ptr<ARDOUR::AutomationControl> pan = route->pan_azimuth_control ();
	if (!pan) {
		return jsonrpc_error (id, -32602, "Route has no pan control");
	}

	if (std::string err = hx_control_automation_block_error (session, pan, "Pan", id); !err.empty ()) {
		return err;
	}

	/* Match OSC pan_stereo_position logic. */
	hx_auto_touch_set_value (session, pan, route->pan_azimuth_control ()->interface_to_internal (*position), PBD::Controllable::NoGroup);

	std::string structured = track_info_json (route);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Route pan updated\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_track_set_send_level_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string           route_id   = root.get<std::string> ("params.arguments.id", "");
	const int                   send_index = root.get<int> ("params.arguments.sendIndex", -1);
	const std::optional<double> position   = get_optional_std<double> (root, "params.arguments.position");
	const std::optional<double> db         = get_optional_std<double> (root, "params.arguments.db");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing route id");
	}
	if (send_index < 0) {
		return jsonrpc_error (id, -32602, "Invalid sendIndex (expected >= 0)");
	}
	if (!position && !db) {
		return jsonrpc_error (id, -32602, "Provide one of: position (0.0 to 1.0) or db");
	}
	if (position && db) {
		return jsonrpc_error (id, -32602, "Provide only one of: position or db");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}

	const uint32_t                     sid       = (uint32_t)send_index;
	std::shared_ptr<ARDOUR::Processor> send_proc = route->nth_send (sid);
	if (!send_proc) {
		return jsonrpc_error (id, -32602, "Send not found");
	}

	std::shared_ptr<ARDOUR::AutomationControl> send_gain = route->send_level_controllable (sid);
	if (!send_gain) {
		return jsonrpc_error (id, -32602, "Send has no level control");
	}

	if (std::string err = hx_control_automation_block_error (session, send_gain, "Send level", id); !err.empty ()) {
		return err;
	}

	double internal_gain = send_gain->get_value ();
	if (position) {
		if (!valid_fader_position (*position)) {
			return jsonrpc_error (id, -32602, "Invalid send position (expected 0.0 to 1.0)");
		}

		/* Match OSC /strip/send/fader behavior. */
		internal_gain = send_gain->interface_to_internal (*position);
	} else {
		if (!valid_fader_db (*db)) {
			return jsonrpc_error (id, -32602, "Invalid dB value (expected -193.0 to +6.0 dB; use -193.0 for silence)");
		}

		/* Match OSC /strip/send/gain behavior. */
		internal_gain = db_to_gain_with_floor (*db);
	}

	if (!std::isfinite (internal_gain)) {
		return jsonrpc_error (id, -32602, "Invalid mapped send gain");
	}

	internal_gain = std::max (send_gain->lower (), std::min (send_gain->upper (), internal_gain));
	hx_auto_touch_set_value (session, send_gain, internal_gain, PBD::Controllable::NoGroup);

	std::string structured = send_level_json (route, sid);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Send level updated\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_track_add_send_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string           route_id   = root.get<std::string> ("params.arguments.id", "");
	const std::string           target_id  = root.get<std::string> ("params.arguments.targetId", "");
	const std::optional<double> position   = get_optional_std<double> (root, "params.arguments.position");
	const std::optional<double> db         = get_optional_std<double> (root, "params.arguments.db");
	const std::optional<bool>   enabled    = get_optional_std<bool> (root, "params.arguments.enabled");
	const std::optional<bool>   post_fader = get_optional_std<bool> (root, "params.arguments.postFader");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing source route id");
	}
	if (target_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing target route id");
	}
	if (position && db) {
		return jsonrpc_error (id, -32602, "Provide only one of: position or db");
	}
	if (position && !valid_fader_position (*position)) {
		return jsonrpc_error (id, -32602, "Invalid send position (expected 0.0 to 1.0)");
	}
	if (db && !valid_fader_db (*db)) {
		return jsonrpc_error (id, -32602, "Invalid dB value (expected -193.0 to +6.0 dB; use -193.0 for silence)");
	}

	const std::shared_ptr<ARDOUR::Route> route        = route_by_mcp_id (session, route_id);
	const std::shared_ptr<ARDOUR::Route> target_route = route_by_mcp_id (session, target_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Source route not found");
	}
	if (!target_route) {
		return jsonrpc_error (id, -32602, "Target route not found");
	}
	if (route->id () == target_route->id ()) {
		return jsonrpc_error (id, -32602, "Cannot add send to the same route");
	}
	if (route->is_singleton ()) {
		return jsonrpc_error (id, -32602, "Cannot add send from singleton route");
	}
	if (target_route->is_singleton ()) {
		return jsonrpc_error (id, -32602, "Cannot add send to singleton route");
	}
	std::shared_ptr<ARDOUR::Route> monitor_out = session.monitor_out ();
	if (monitor_out && monitor_out->id () == target_route->id ()) {
		return jsonrpc_error (id, -32602, "Cannot add aux send to monitor route");
	}

	const bool                         existed_before = (route->internal_send_for (target_route) != 0);
	std::shared_ptr<ARDOUR::Processor> before;
	if (post_fader) {
		before = route->before_processor_for_placement (*post_fader ? ARDOUR::PostFader : ARDOUR::PreFader);
	}
	const int rc = route->add_aux_send (target_route, before);
	if (rc != 0) {
		return jsonrpc_error (id, -32000, "Failed to add send");
	}

	uint32_t sid = 0;
	if (!find_internal_send_index (route, target_route, sid)) {
		return jsonrpc_error (id, -32000, "Send not found after add");
	}

	std::shared_ptr<ARDOUR::AutomationControl> send_gain = route->send_level_controllable (sid);
	if (position || db) {
		if (!send_gain) {
			return jsonrpc_error (id, -32602, "Send has no level control");
		}

		double internal_gain = send_gain->get_value ();
		if (position) {
			internal_gain = send_gain->interface_to_internal (*position);
		} else {
			internal_gain = db_to_gain_with_floor (*db);
		}

		if (!std::isfinite (internal_gain)) {
			return jsonrpc_error (id, -32602, "Invalid mapped send gain");
		}

		internal_gain = std::max (send_gain->lower (), std::min (send_gain->upper (), internal_gain));
		hx_auto_touch_set_value (session, send_gain, internal_gain, PBD::Controllable::NoGroup);
	}

	if (enabled) {
		std::shared_ptr<ARDOUR::AutomationControl> send_enable = route->send_enable_controllable (sid);
		if (send_enable) {
			send_enable->set_value (*enabled ? 1.0 : 0.0, PBD::Controllable::NoGroup);
		} else {
			std::shared_ptr<ARDOUR::Processor> send_proc = route->nth_send (sid);
			if (!send_proc) {
				return jsonrpc_error (id, -32000, "Send not found while setting enabled state");
			}
			send_proc->enable (*enabled);
		}
	}

	std::ostringstream structured;
	structured << "{\"created\":" << (existed_before ? "false" : "true")
	           << ",\"send\":" << send_level_json (route, sid)
	           << ",\"sends\":" << send_list_json (route)
	           << "}";

	const char* text = existed_before ? "Send already existed; state updated" : "Send added";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + text + "\"}],\"structuredContent\":" + structured.str () + "}");
}

static std::string
handle_track_set_send_position_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string         route_id   = root.get<std::string> ("params.arguments.id", "");
	const int                 send_index = root.get<int> ("params.arguments.sendIndex", -1);
	const std::optional<bool> post_fader = get_optional_std<bool> (root, "params.arguments.postFader");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing route id");
	}
	if (send_index < 0) {
		return jsonrpc_error (id, -32602, "Invalid sendIndex (expected >= 0)");
	}
	if (!post_fader) {
		return jsonrpc_error (id, -32602, "Missing postFader boolean");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}

	uint32_t    sid = 0;
	std::string err;
	if (!recreate_aux_send_with_position (route, (uint32_t)send_index, *post_fader, sid, err)) {
		return jsonrpc_error (id, -32000, err.empty () ? "Failed to set send position" : err);
	}

	std::string structured = send_level_json (route, sid);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Send position updated\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_track_remove_send_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string route_id   = root.get<std::string> ("params.arguments.id", "");
	const int         send_index = root.get<int> ("params.arguments.sendIndex", -1);
	const std::string target_id  = root.get<std::string> ("params.arguments.targetId", "");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing route id");
	}
	if (send_index < 0) {
		return jsonrpc_error (id, -32602, "Invalid sendIndex (expected >= 0)");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}

	const uint32_t                     sid       = (uint32_t)send_index;
	std::shared_ptr<ARDOUR::Processor> send_proc = route->nth_send (sid);
	if (!send_proc) {
		return jsonrpc_error (id, -32602, "Send not found");
	}

	std::ostringstream removed;
	removed << "{\"routeId\":\"" << json_escape (route->id ().to_s ()) << "\""
	        << ",\"routeName\":\"" << json_escape (route->name ()) << "\""
	        << ",\"sendIndex\":" << sid
	        << ",\"name\":\"" << json_escape (route->send_name (sid)) << "\""
	        << ",\"active\":" << (send_proc->active () ? "true" : "false")
	        << ",\"preFader\":" << (send_proc->get_pre_fader () ? "true" : "false")
	        << ",\"postFader\":" << (send_proc->get_pre_fader () ? "false" : "true");

	std::shared_ptr<ARDOUR::InternalSend> isend = std::dynamic_pointer_cast<ARDOUR::InternalSend> (send_proc);
	if (isend) {
		std::shared_ptr<ARDOUR::Route> target_route = isend->target_route ();
		if (!target_id.empty ()) {
			if (!target_route) {
				return jsonrpc_error (id, -32602, "Internal send has no target route");
			}
			if (target_route->id ().to_s () != target_id) {
				return jsonrpc_error (id, -32602, "Send targetId mismatch");
			}
		}
		if (target_route) {
			removed << ",\"targetRouteId\":\"" << json_escape (target_route->id ().to_s ()) << "\""
			        << ",\"targetRouteName\":\"" << json_escape (target_route->name ()) << "\"";
		}
	} else if (!target_id.empty ()) {
		return jsonrpc_error (id, -32602, "targetId is only supported for internal sends");
	}
	removed << "}";

	if (route->remove_processor (send_proc) != 0) {
		return jsonrpc_error (id, -32000, "Failed to remove send");
	}

	std::ostringstream structured;
	structured << "{\"removed\":true"
	           << ",\"routeId\":\"" << json_escape (route->id ().to_s ()) << "\""
	           << ",\"routeName\":\"" << json_escape (route->name ()) << "\""
	           << ",\"sendIndex\":" << sid
	           << ",\"removedSend\":" << removed.str ()
	           << ",\"sends\":" << send_list_json (route)
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Send removed\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_track_set_fader_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string           route_id = root.get<std::string> ("params.arguments.id", "");
	const std::optional<double> position = get_optional_std<double> (root, "params.arguments.position");
	const std::optional<double> db       = get_optional_std<double> (root, "params.arguments.db");

	if (route_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing track id");
	}
	if (!position && !db) {
		return jsonrpc_error (id, -32602, "Provide one of: position (0.0 to 1.0) or db");
	}
	if (position && db) {
		return jsonrpc_error (id, -32602, "Provide only one of: position or db");
	}

	const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (session, route_id);
	if (!route) {
		return jsonrpc_error (id, -32602, "Route not found");
	}

	std::shared_ptr<ARDOUR::AutomationControl> gain = route->gain_control ();
	if (!gain) {
		return jsonrpc_error (id, -32602, "Track has no gain control");
	}

	if (std::string err = hx_control_automation_block_error (session, gain, "Fader", id); !err.empty ()) {
		return err;
	}

	double internal_gain = gain->get_value ();
	if (position) {
		if (!valid_fader_position (*position)) {
			return jsonrpc_error (id, -32602, "Invalid fader position (expected 0.0 to 1.0)");
		}

		/* Match OSC behavior for /fader: convert surface position to internal gain value. */
		internal_gain = gain->interface_to_internal (*position);
	} else {
		if (!valid_fader_db (*db)) {
			return jsonrpc_error (id, -32602, "Invalid dB value (expected -193.0 to +6.0 dB; use -193.0 for silence)");
		}

		/* Match OSC behavior for /gain: map dB to coefficient, then clamp to control bounds. */
		internal_gain = db_to_gain_with_floor (*db);
		internal_gain = std::max (gain->lower (), std::min (gain->upper (), internal_gain));
	}

	hx_auto_touch_set_value (session, gain, internal_gain, PBD::Controllable::NoGroup);

	std::string structured = track_fader_json (route);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Track fader updated\"}],\"structuredContent\":") + structured + "}");
}

static bool
dispatch_track_tool_call (ARDOUR::Session& session, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "track/get_info") {
		response = handle_track_get_info_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/get_regions") {
		response = handle_track_get_regions_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/get_fader") {
		response = handle_track_get_fader_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/select") {
		response = handle_track_select_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/rename") {
		response = handle_track_rename_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/set_mute") {
		response = handle_track_set_mute_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/set_solo") {
		response = handle_track_set_solo_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/set_rec_enable") {
		response = handle_track_set_rec_enable_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/set_rec_safe") {
		response = handle_track_set_rec_safe_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/set_pan") {
		response = handle_track_set_pan_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/set_send_level") {
		response = handle_track_set_send_level_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/add_send") {
		response = handle_track_add_send_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/set_send_position") {
		response = handle_track_set_send_position_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/remove_send") {
		response = handle_track_remove_send_tool (session, root, id);
		return true;
	}
	if (tool_name == "track/set_fader") {
		response = handle_track_set_fader_tool (session, root, id);
		return true;
	}

	return false;
}

static std::string
handle_session_get_info_tool (ARDOUR::Session& session, const std::string& id)
{
	std::string structured = session_info_json (session);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Session info\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_session_save_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string snapshot_name      = root.get<std::string> ("params.arguments.snapshotName", "");
	const bool        switch_to_snapshot = root.get<bool> ("params.arguments.switchToSnapshot", false);

	const int rc = session.save_state (snapshot_name, false, switch_to_snapshot);
	if (rc != 0) {
		return jsonrpc_error (id, -32000, "Failed to save session state");
	}

	std::ostringstream structured;
	structured << "{\"saved\":true";
	if (snapshot_name.empty ()) {
		structured << ",\"requestedSnapshotName\":null";
	} else {
		structured << ",\"requestedSnapshotName\":\"" << json_escape (snapshot_name) << "\"";
	}
	structured << ",\"switchToSnapshot\":" << (switch_to_snapshot ? "true" : "false")
	           << ",\"currentSnapshotName\":\"" << json_escape (session.snap_name ()) << "\""
	           << ",\"session\":" << session_info_json (session)
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Session saved\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_session_undo_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const int64_t count_in = root.get<int64_t> ("params.arguments.count", 1);
	if (count_in < 1 || count_in > 1024) {
		return jsonrpc_error (id, -32602, "Invalid count (expected 1..1024)");
	}
	const uint32_t count = (uint32_t)count_in;

	const uint32_t undo_before = session.undo_depth ();
	const uint32_t redo_before = session.redo_depth ();
	session.undo (count);
	const uint32_t undo_after = session.undo_depth ();
	const uint32_t redo_after = session.redo_depth ();

	std::ostringstream structured;
	structured << "{\"countRequested\":" << count
	           << ",\"undoDepthBefore\":" << undo_before
	           << ",\"redoDepthBefore\":" << redo_before
	           << ",\"undoDepthAfter\":" << undo_after
	           << ",\"redoDepthAfter\":" << redo_after
	           << ",\"nextUndo\":\"" << json_escape (session.next_undo ()) << "\""
	           << ",\"nextRedo\":\"" << json_escape (session.next_redo ()) << "\""
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Undo applied\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_session_redo_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const int64_t count_in = root.get<int64_t> ("params.arguments.count", 1);
	if (count_in < 1 || count_in > 1024) {
		return jsonrpc_error (id, -32602, "Invalid count (expected 1..1024)");
	}
	const uint32_t count = (uint32_t)count_in;

	const uint32_t undo_before = session.undo_depth ();
	const uint32_t redo_before = session.redo_depth ();
	session.redo (count);
	const uint32_t undo_after = session.undo_depth ();
	const uint32_t redo_after = session.redo_depth ();

	std::ostringstream structured;
	structured << "{\"countRequested\":" << count
	           << ",\"undoDepthBefore\":" << undo_before
	           << ",\"redoDepthBefore\":" << redo_before
	           << ",\"undoDepthAfter\":" << undo_after
	           << ",\"redoDepthAfter\":" << redo_after
	           << ",\"nextUndo\":\"" << json_escape (session.next_undo ()) << "\""
	           << ",\"nextRedo\":\"" << json_escape (session.next_redo ()) << "\""
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Redo applied\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_session_rename_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::string new_name = root.get<std::string> ("params.arguments.newName", "");
	if (new_name.empty ()) {
		return jsonrpc_error (id, -32602, "Missing newName");
	}

	const std::string illegal = ARDOUR::Session::session_name_is_legal (new_name);
	if (!illegal.empty ()) {
		return jsonrpc_error (id, -32602, std::string ("Session name contains illegal character: ") + illegal);
	}

	const std::string old_name = session.name ();
	const int         rc       = session.rename (new_name);
	if (rc == -1) {
		return jsonrpc_error (id, -32000, "Session name already exists");
	}
	if (rc != 0) {
		return jsonrpc_error (id, -32000, "Renaming session failed");
	}

	std::ostringstream structured;
	structured << "{\"oldName\":\"" << json_escape (old_name) << "\""
	           << ",\"newName\":\"" << json_escape (session.name ()) << "\""
	           << ",\"session\":" << session_info_json (session)
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Session renamed\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_session_quick_snapshot_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const bool        switch_to_snapshot = root.get<bool> ("params.arguments.switchToSnapshot", false);
	const std::string before_snapshot    = session.snap_name ();
	const std::string snapshot_name      = quick_snapshot_name_localtime ();

	/* Match ARDOUR_UI::quick_snapshot_session behavior without invoking GUI actions. */
	if (switch_to_snapshot && session.dirty ()) {
		if (session.save_state ("") != 0) {
			return jsonrpc_error (id, -32000, "Failed to save current session before quick snapshot");
		}
	}
	if (session.save_state (snapshot_name, false, switch_to_snapshot) != 0) {
		return jsonrpc_error (id, -32000, "Quick snapshot save failed");
	}

	std::ostringstream structured;
	structured << "{\"switchToSnapshot\":" << (switch_to_snapshot ? "true" : "false")
	           << ",\"snapshotName\":\"" << json_escape (snapshot_name) << "\""
	           << ",\"snapshotNameBefore\":\"" << json_escape (before_snapshot) << "\""
	           << ",\"snapshotNameAfter\":\"" << json_escape (session.snap_name ()) << "\""
	           << ",\"session\":" << session_info_json (session)
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Quick snapshot requested\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_session_store_mixer_scene_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const int64_t index_in = root.get<int64_t> ("params.arguments.index", -1);
	if (index_in < 0 || index_in > 1024) {
		return jsonrpc_error (id, -32602, "Invalid index (expected 0..1024)");
	}
	const size_t index = (size_t)index_in;
	session.store_nth_mixer_scene (index);

	std::ostringstream structured;
	structured << "{\"index\":" << index
	           << ",\"stored\":true}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Mixer scene stored\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_session_recall_mixer_scene_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const int64_t index_in = root.get<int64_t> ("params.arguments.index", -1);
	if (index_in < 0 || index_in > 1024) {
		return jsonrpc_error (id, -32602, "Invalid index (expected 0..1024)");
	}
	const size_t index = (size_t)index_in;
	const bool   ok    = session.apply_nth_mixer_scene (index);
	if (!ok) {
		return jsonrpc_error (id, -32000, "Mixer scene recall failed");
	}

	std::ostringstream structured;
	structured << "{\"index\":" << index
	           << ",\"recalled\":true}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Mixer scene recalled\"}],\"structuredContent\":") + structured.str () + "}");
}

static bool
dispatch_session_tool_call (ARDOUR::Session& session, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "session/get_info") {
		response = handle_session_get_info_tool (session, id);
		return true;
	}
	if (tool_name == "session/save") {
		response = handle_session_save_tool (session, root, id);
		return true;
	}
	if (tool_name == "session/undo") {
		response = handle_session_undo_tool (session, root, id);
		return true;
	}
	if (tool_name == "session/redo") {
		response = handle_session_redo_tool (session, root, id);
		return true;
	}
	if (tool_name == "session/rename") {
		response = handle_session_rename_tool (session, root, id);
		return true;
	}
	if (tool_name == "session/quick_snapshot") {
		response = handle_session_quick_snapshot_tool (session, root, id);
		return true;
	}
	if (tool_name == "session/store_mixer_scene") {
		response = handle_session_store_mixer_scene_tool (session, root, id);
		return true;
	}
	if (tool_name == "session/recall_mixer_scene") {
		response = handle_session_recall_mixer_scene_tool (session, root, id);
		return true;
	}

	return false;
}

static std::string
handle_transport_get_state_tool (ARDOUR::Session& session, const std::string& id)
{
	std::string structured = transport_state_json (session);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Transport state\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_transport_locate_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::optional<int64_t> sample_opt      = get_optional_std<int64_t> (root, "params.arguments.sample");
	samplepos_t                  target_sample   = 0;
	bool                         have_bbt_target = false;
	std::string                  bbt_error;
	if (!parse_optional_bbt_target_sample (root, "params.arguments", target_sample, have_bbt_target, bbt_error)) {
		return jsonrpc_error (id, -32602, bbt_error);
	}

	if (sample_opt && have_bbt_target) {
		return jsonrpc_error (id, -32602, "Provide either sample or bar+beat, not both");
	}
	if (!sample_opt && !have_bbt_target) {
		return jsonrpc_error (id, -32602, "Missing target position (provide sample or bar+beat)");
	}

	if (sample_opt) {
		if (*sample_opt < 0) {
			return jsonrpc_error (id, -32602, "Invalid sample (expected >= 0)");
		}
		target_sample = (samplepos_t)*sample_opt;
	}

	session.request_locate (target_sample, false, ARDOUR::RollIfAppropriate);

	/* Hypnomix: answer once the locate has landed (bounded), so a transport_get_state right after reads the new
	 * position. A locate sent while a stop is still declicking is deferred by the engine and lands after it. */
	bool landed = false;
	if (!session.actively_recording ()) {
		const samplecnt_t slack = std::max<samplecnt_t> (1, session.sample_rate () / 2);
		landed = hx_wait_transport ([&session, target_sample, slack] () {
			const samplepos_t now      = session.transport_sample ();
			const bool        stopping = session.transport_stopped_or_stopping () && !session.transport_stopped ();
			return !stopping && !session.transport_locating () && !session.transport_work_pending () && now >= target_sample && now - target_sample < slack;
		}, 2000);
	}

	std::ostringstream structured;
	structured << "{\"requestedSample\":" << target_sample
	           << ",\"requestedBbt\":" << bbt_json_at_sample (target_sample)
	           << ",\"landed\":" << (landed ? "true" : "false")
	           << ",\"transport\":" << (landed ? transport_state_json (session) : transport_state_json_at_sample (session, target_sample))
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Transport locate requested\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_transport_goto_start_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const bool and_roll = root.get<bool> ("params.arguments.andRoll", false);
	session.goto_start (and_roll);
	std::string structured = transport_state_json (session);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Transport moved to start\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_transport_goto_end_tool (ARDOUR::Session& session, const std::string& id)
{
	session.goto_end ();
	std::string structured = transport_state_json (session);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Transport moved to end\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_transport_prev_marker_tool (ARDOUR::Session& session, const std::string& id)
{
	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return jsonrpc_error (id, -32602, "Session locations unavailable");
	}

	const samplepos_t   now_sample = session.transport_sample ();
	Temporal::timepos_t pos        = locations->first_mark_before_flagged (
            Temporal::timepos_t (now_sample),
            true,
            ARDOUR::Location::Flags (0),
            ARDOUR::Location::Flags (0),
            ARDOUR::Location::Flags (0));

	/* Match Editor behavior while rolling: skip the current/very-near mark. */
	if (pos != Temporal::timepos_t::max (Temporal::AudioTime) && session.transport_rolling ()) {
		if ((now_sample - pos.samples ()) < (session.sample_rate () / 2)) {
			Temporal::timepos_t prior = locations->first_mark_before (pos, true);
			if (prior != Temporal::timepos_t::max (Temporal::AudioTime)) {
				pos = prior;
			}
		}
	}

	std::ostringstream structured;
	if (pos == Temporal::timepos_t::max (Temporal::AudioTime)) {
		structured << "{\"moved\":false,\"transport\":" << transport_state_json (session) << "}";
		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"No previous marker\"}],\"structuredContent\":") + structured.str () + "}");
	}

	session.request_locate (pos.samples ());

	structured << "{\"moved\":true"
	           << ",\"targetSample\":" << pos.samples ()
	           << ",\"targetBbt\":" << bbt_json_at_sample (pos.samples ())
	           << ",\"transport\":" << transport_state_json_at_sample (session, pos.samples ())
	           << "}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Moved to previous marker\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_transport_next_marker_tool (ARDOUR::Session& session, const std::string& id)
{
	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return jsonrpc_error (id, -32602, "Session locations unavailable");
	}

	Temporal::timepos_t pos = locations->first_mark_after_flagged (
	    Temporal::timepos_t (session.transport_sample () + 1),
	    true,
	    ARDOUR::Location::Flags (0),
	    ARDOUR::Location::Flags (0),
	    ARDOUR::Location::Flags (0));

	std::ostringstream structured;
	if (pos == Temporal::timepos_t::max (Temporal::AudioTime)) {
		structured << "{\"moved\":false,\"transport\":" << transport_state_json (session) << "}";
		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"No next marker\"}],\"structuredContent\":") + structured.str () + "}");
	}

	session.request_locate (pos.samples ());

	structured << "{\"moved\":true"
	           << ",\"targetSample\":" << pos.samples ()
	           << ",\"targetBbt\":" << bbt_json_at_sample (pos.samples ())
	           << ",\"transport\":" << transport_state_json_at_sample (session, pos.samples ())
	           << "}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Moved to next marker\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_transport_loop_toggle_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return jsonrpc_error (id, -32602, "Session locations unavailable");
	}

	ARDOUR::Location* loop_loc = locations->auto_loop_location ();
	if (!loop_loc) {
		return jsonrpc_error (id, -32602, "Auto-loop range not set");
	}

	const std::optional<bool> enabled_opt       = get_optional_std<bool> (root, "params.arguments.enabled");
	const bool                requested_enabled = enabled_opt ? *enabled_opt : !session.get_play_loop ();
	const bool                loop_is_mode      = ARDOUR::Config->get_loop_is_mode ();
	const bool                was_rolling       = session.transport_rolling ();

	if (session.get_play_loop () != requested_enabled) {
		if (requested_enabled) {
			/* Match BasicUI/OSC semantics: loop-is-mode does not force roll. */
			if (loop_is_mode) {
				session.request_play_loop (true, false);
			} else {
				session.request_play_loop (true, true);
				/* Ensure transport-state UI updates if SetLoop and roll requests race. */
				if (!was_rolling) {
					session.request_roll ();
				}
			}
		} else {
			session.request_play_loop (false);
		}
	}

	/* Match BasicUI: loop toggle should unhide the loop range. */
	loop_loc->set_hidden (false, 0);

	std::ostringstream structured;
	structured << "{\"requestedEnabled\":" << (requested_enabled ? "true" : "false")
	           << ",\"loopIsMode\":" << (loop_is_mode ? "true" : "false")
	           << ",\"rollingBefore\":" << (was_rolling ? "true" : "false")
	           << ",\"playLoop\":" << (session.get_play_loop () ? "true" : "false")
	           << ",\"transport\":" << transport_state_json (session)
	           << ",\"loop\":" << special_range_json (*loop_loc, "auto_loop")
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Loop playback updated\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_transport_get_record_mode_tool (ARDOUR::Session& session, const std::string& id)
{
	std::string mode = record_mode_string (session.config.get_record_mode ());
	std::ostringstream st;
	st << "{\"recordMode\":\"" << mode << "\",\"transport\":" << transport_state_json (session) << "}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Record mode is ") + mode + "\"}],\"structuredContent\":" + st.str () + "}");
}

static std::string
handle_transport_set_record_mode_tool (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	auto args_opt = root.get_child_optional ("params.arguments");
	std::string mode_s = args_opt ? args_opt->get<std::string> ("mode", "") : "";
	ARDOUR::RecordMode mode = ARDOUR::RecLayered;
	if (mode_s == "layered") {
		mode = ARDOUR::RecLayered;
	} else if (mode_s == "non_layered") {
		mode = ARDOUR::RecNonLayered;
	} else if (mode_s == "sound_on_sound") {
		mode = ARDOUR::RecSoundOnSound;
	} else {
		return jsonrpc_error (id, -32602, "mode must be one of: layered, non_layered, sound_on_sound.");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, mode, mode_s, id] () -> std::string {
		sess->config.set_record_mode (mode);
		sess->set_dirty ();
		std::ostringstream st;
		st << "{\"recordMode\":\"" << mode_s << "\",\"transport\":" << transport_state_json (*sess) << "}";
		return hx_result (id, "Record mode set to " + mode_s, st.str ());
	});
}

static std::string
handle_transport_set_punch_tool (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	std::optional<bool> pi = get_optional_std<bool> (root, "params.arguments.punchIn");
	if (!pi) {
		pi = get_optional_std<bool> (root, "params.arguments.punch_in");
	}
	std::optional<bool> po = get_optional_std<bool> (root, "params.arguments.punchOut");
	if (!po) {
		po = get_optional_std<bool> (root, "params.arguments.punch_out");
	}
	if (!pi && !po) {
		return jsonrpc_error (id, -32602, "Pass punchIn and/or punchOut boolean.");
	}
	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 5000, [sess, pi, po, id] () -> std::string {
		if (pi) {
			sess->config.set_punch_in (*pi);
		}
		if (po) {
			sess->config.set_punch_out (*po);
		}
		sess->set_dirty ();
		std::ostringstream st;
		st << "{\"punchIn\":" << (sess->config.get_punch_in () ? "true" : "false")
		   << ",\"punchOut\":" << (sess->config.get_punch_out () ? "true" : "false")
		   << ",\"transport\":" << transport_state_json (*sess) << "}";
		return hx_result (id, "Auto-punch state updated", st.str ());
	});
}

static std::string
handle_transport_set_record_enable_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const bool                requested_enabled = root.get<bool> ("params.arguments.enabled");
	const ARDOUR::RecordState status_before     = session.record_status ();

	if (requested_enabled) {
		session.maybe_enable_record ();
	} else {
		session.disable_record (false, true);
	}

	const ARDOUR::RecordState status_after = session.record_status ();

	std::ostringstream structured;
	structured << "{\"requestedEnabled\":" << (requested_enabled ? "true" : "false")
	           << ",\"recordEnabled\":" << (session.get_record_enabled () ? "true" : "false")
	           << ",\"recordStatusBefore\":\"" << record_state_string (status_before) << "\""
	           << ",\"recordStatusAfter\":\"" << record_state_string (status_after) << "\""
	           << ",\"transport\":" << transport_state_json (session)
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Global record-enable updated\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_transport_set_speed_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::optional<double> speed_opt = get_optional_std<double> (root, "params.arguments.speed");
	if (!speed_opt || !std::isfinite (*speed_opt)) {
		return jsonrpc_error (id, -32602, "Missing or invalid speed");
	}
	if (std::abs (*speed_opt) < 1e-12) {
		return jsonrpc_error (id, -32602, "Invalid speed 0. Use transport/stop to stop playback");
	}

	const double speed = *speed_opt;
	/* Match OSC/BasicUI set_transport_speed behavior. */
	session.request_roll (ARDOUR::TRS_UI);
	session.request_transport_speed (speed, ARDOUR::TRS_UI);

	std::ostringstream structured;
	structured << "{\"requestedSpeed\":" << speed
	           << ",\"actualSpeed\":" << session.actual_speed ()
	           << ",\"transport\":" << transport_state_json (session)
	           << "}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Transport speed updated\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_transport_play_tool (ARDOUR::Session& session, const std::string& id)
{
	session.request_roll ();
	std::string structured = transport_state_json_override (session, session.transport_sample (), true, session.default_play_speed (), "rolling");
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Transport play requested\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_transport_stop_tool (ARDOUR::Session& session, const std::string& id)
{
	session.request_stop ();
	/* Hypnomix: reply only once the transport has really stopped (declick done, butler work finished), so the
	 * next call (a locate, a cue launch, a get_state) sees a stopped transport. Stop-on-grid waits for the bar. */
	const int timeout_ms = ARDOUR::Config->get_stop_on_grid () ? 12000 : 2000;
	/* first let the process thread take the request (and any play queued just before it) */
	hx_wait_process_cycles (250);
	if (!hx_wait_transport ([&session] () { return hx_transport_stop_settled (session); }, timeout_ms)) {
		return jsonrpc_error (id, -32000, string_compose ("The transport did not stop within %1 s (now %2 at sample %3)", timeout_ms / 1000,
		                                                  transport_state_string (session), session.transport_sample ()));
	}
	std::string structured = transport_state_json (session);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Transport stopped\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_transport_set_sync_source_tool (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	auto src_opt = get_optional_std<std::string> (root, "params.arguments.source");
	if (!src_opt || src_opt->empty ()) {
		return jsonrpc_error (id, -32602, "Missing required argument 'source' (expected internal, midi_clock, mtc, ltc, or link).");
	}
	const std::string src_str = *src_opt;

	bool has_enabled = false;
	bool enabled = (src_str != "internal");
	if (auto en_node = root.get_child_optional ("params.arguments.enabled")) {
		const std::string en_raw = en_node->data ();
		if (en_raw != "true" && en_raw != "false") {
			return jsonrpc_error (id, -32602, "Argument 'enabled' must be a boolean (true or false).");
		}
		enabled = (en_raw == "true");
		has_enabled = true;
	}

	if (src_str == "link") {
		auto& bridge = hx_link_for_session (session, loop);
		bridge.set_enabled (enabled);
		if (enabled) {
			session.config.set_external_sync (false);
		}
		std::ostringstream ss;
		ss << "{\"syncSource\":\"" << (enabled ? "link" : "internal") << "\""
		   << ",\"externalSync\":" << (enabled ? "true" : "false")
		   << ",\"persisted\":false"
		   << ",\"link\":" << hx_link_state_json (session, loop)
		   << ",\"transport\":" << transport_state_json (session)
		   << "}";
		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Ableton Link sync updated (not persisted across session reopen)\"}],\"structuredContent\":") + ss.str () + "}");
	}

	ARDOUR::SyncSource sync_src = ARDOUR::Engine;
	bool is_internal = false;
	if (src_str == "internal") {
		is_internal = true;
		if (!has_enabled) {
			enabled = false;
		}
	} else if (src_str == "midi_clock") {
		sync_src = ARDOUR::MIDIClock;
	} else if (src_str == "mtc") {
		sync_src = ARDOUR::MTC;
	} else if (src_str == "ltc") {
		sync_src = ARDOUR::LTC;
	} else {
		return jsonrpc_error (id, -32602, std::string ("Unknown sync source '") + src_str + "': expected internal, midi_clock, mtc, ltc, or link.");
	}

	std::string in_port_name;
	std::vector<std::string> in_conns;
	if (!is_internal) {
		auto& tmm = ARDOUR::TransportMasterManager::instance ();
		auto target = tmm.master_by_type (sync_src);
		if (!target) {
			return jsonrpc_error (id, -32001, std::string ("Transport master for '") + src_str + "' is not available.");
		}
		std::string resolved_port;
		if (auto p_opt = get_optional_std<std::string> (root, "params.arguments.port")) {
			if (!p_opt->empty ()) {
				if (!target->port ()) {
					return jsonrpc_error (id, -32001, std::string ("Sync source '") + src_str + "' has no input port.");
				}
				if (target->port ()->type () == ARDOUR::DataType::MIDI) {
					std::string err;
					resolved_port = hxm_resolve_port (*p_opt, /*for_input=*/true, err);
					if (resolved_port.empty ()) {
						return jsonrpc_error (id, -32602, err);
					}
				} else {
					std::vector<std::string> audio_ports;
					ARDOUR::AudioEngine::instance ()->get_ports ("", ARDOUR::DataType::AUDIO, ARDOUR::IsOutput, audio_ports);
					if (std::find (audio_ports.begin (), audio_ports.end (), *p_opt) == audio_ports.end ()) {
						return jsonrpc_error (id, -32602, std::string ("Unknown audio input port '") + *p_opt + "' for " + src_str + ".");
					}
					resolved_port = *p_opt;
				}
			}
		}
		if (target->port ()) {
			in_port_name = target->port ()->name ();
			if (!resolved_port.empty ()) {
				target->port ()->disconnect_all ();
				if (target->port ()->connect (resolved_port) != 0) {
					return jsonrpc_error (id, -32001, std::string ("Could not connect sync input port to '") + resolved_port + "'.");
				}
			}
			in_conns = hxm_connections (target->port ());
		}
		if (tmm.set_current (sync_src) != 0) {
			return jsonrpc_error (id, -32001, std::string ("Transport master for '") + src_str + "' is not available.");
		}
		hx_link_disable_if_active ();
		session.config.set_external_sync (enabled);
	} else {
		hx_link_disable_if_active ();
		session.config.set_external_sync (false);
	}

	std::ostringstream ss;
	ss << "{\"syncSource\":\"" << (session.config.get_external_sync () ? src_str : std::string ("internal")) << "\""
	   << ",\"externalSync\":" << (session.config.get_external_sync () ? "true" : "false")
	   << ",\"inputPort\":\"" << json_escape (in_port_name) << "\""
	   << ",\"connections\":" << hxm_str_list (in_conns)
	   << ",\"transport\":" << transport_state_json (session)
	   << "}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Transport sync source updated\"}],\"structuredContent\":") + ss.str () + "}");
}

static bool
dispatch_transport_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	/* Hypnomix: an export rolls the transport itself; a stop or locate in the middle silently cuts the bounce
	 * short (a scan would then judge a half-silent mix). Only reading the state is allowed meanwhile. */
	if (tool_name.compare (0, 10, "transport/") == 0 && tool_name != "transport/get_state" && tool_name != "transport/get_record_mode") {
		std::lock_guard<std::mutex> lk (hx_export_mutex);
		if (hx_export_active) {
			response = jsonrpc_error (id, -32003, std::string ("An export is running (") + hx_export_active->id + "): the transport is busy until it finishes; check export_status");
			return true;
		}
	}
	if (tool_name == "transport/get_state") {
		response = handle_transport_get_state_tool (session, id);
		return true;
	}
	if (tool_name == "transport/locate") {
		response = handle_transport_locate_tool (session, root, id);
		return true;
	}
	if (tool_name == "transport/goto_start") {
		response = handle_transport_goto_start_tool (session, root, id);
		return true;
	}
	if (tool_name == "transport/goto_end") {
		response = handle_transport_goto_end_tool (session, id);
		return true;
	}
	if (tool_name == "transport/prev_marker") {
		response = handle_transport_prev_marker_tool (session, id);
		return true;
	}
	if (tool_name == "transport/next_marker") {
		response = handle_transport_next_marker_tool (session, id);
		return true;
	}
	if (tool_name == "transport/loop_toggle") {
		response = handle_transport_loop_toggle_tool (session, root, id);
		return true;
	}
	if (tool_name == "transport/set_record_enable") {
		response = handle_transport_set_record_enable_tool (session, root, id);
		return true;
	}
	if (tool_name == "transport/get_record_mode") {
		response = handle_transport_get_record_mode_tool (session, id);
		return true;
	}
	if (tool_name == "transport/set_record_mode") {
		response = handle_transport_set_record_mode_tool (session, loop, root, id);
		return true;
	}
	if (tool_name == "transport/set_punch") {
		response = handle_transport_set_punch_tool (session, loop, root, id);
		return true;
	}
	if (tool_name == "transport/set_speed") {
		response = handle_transport_set_speed_tool (session, root, id);
		return true;
	}
	if (tool_name == "transport/play") {
		response = handle_transport_play_tool (session, id);
		return true;
	}
	if (tool_name == "transport/stop") {
		response = handle_transport_stop_tool (session, id);
		return true;
	}
	if (tool_name == "transport/set_sync_source") {
		response = handle_transport_set_sync_source_tool (session, loop, root, id);
		return true;
	}

	return false;
}

static std::string
handle_markers_list_tool (ARDOUR::Session& session, const std::string& id)
{
	std::string structured = markers_list_json (session);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Markers listed\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_markers_add_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::optional<std::string> marker_name_opt = get_optional_std<std::string> (root, "params.arguments.name");
	const std::optional<std::string> marker_type_opt = get_optional_std<std::string> (root, "params.arguments.type");
	const std::string                requested_name  = marker_name_opt ? *marker_name_opt : std::string ();
	const std::string                marker_type     = marker_type_opt ? *marker_type_opt : std::string ("mark");

	ARDOUR::Location::Flags marker_flags      = ARDOUR::Location::IsMark;
	std::string             default_name_base = "mark";

	if (marker_type == "mark") {
		marker_flags      = ARDOUR::Location::IsMark;
		default_name_base = "mark";
	} else if (marker_type == "section" || marker_type == "arrangement") {
		marker_flags      = (ARDOUR::Location::Flags) ((uint32_t)ARDOUR::Location::IsMark | (uint32_t)ARDOUR::Location::IsSection);
		default_name_base = "section";
	} else if (marker_type == "scene") {
		marker_flags      = (ARDOUR::Location::Flags) ((uint32_t)ARDOUR::Location::IsMark | (uint32_t)ARDOUR::Location::IsScene);
		default_name_base = "scene";
	} else {
		return jsonrpc_error (id, -32602, "Invalid marker type (expected: mark, section, scene, arrangement)");
	}

	samplepos_t target_sample   = session.audible_sample ();
	bool        have_bbt_target = false;
	std::string bbt_error;
	if (!parse_optional_bbt_target_sample (root, "params.arguments", target_sample, have_bbt_target, bbt_error)) {
		return jsonrpc_error (id, -32602, bbt_error);
	}

	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return jsonrpc_error (id, -32602, "Session locations unavailable");
	}

	std::string marker_name = requested_name;
	if (marker_name.empty ()) {
		locations->next_available_name (marker_name, default_name_base);
	}
	const bool used_default_name = requested_name.empty ();

	const Temporal::timepos_t where (target_sample);
	ARDOUR::Location*         location = new ARDOUR::Location (session, where, where, marker_name, marker_flags);

	/* Match BasicUI::add_marker/OSC behavior: add an undoable marker operation. */
	session.begin_reversible_command ("add marker");
	XMLNode& before = locations->get_state ();
	locations->add (location, true);
	XMLNode& after = locations->get_state ();
	session.add_command (new MementoCommand<ARDOUR::Locations> (*locations, &before, &after));
	session.commit_reversible_command ();

	std::string structured = marker_added_json (*location, used_default_name, requested_name);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Marker added\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_markers_add_range_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::optional<std::string> marker_name_opt = get_optional_std<std::string> (root, "params.arguments.name");
	const std::string                requested_name  = marker_name_opt ? *marker_name_opt : std::string ();
	samplepos_t                      start_sample    = 0;
	samplepos_t                      end_sample      = 0;
	std::string                      range_error;
	if (!parse_range_endpoints (root, "params.arguments", start_sample, end_sample, range_error)) {
		return jsonrpc_error (id, -32602, range_error);
	}

	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return jsonrpc_error (id, -32602, "Session locations unavailable");
	}

	std::string marker_name = requested_name;
	if (marker_name.empty ()) {
		locations->next_available_name (marker_name, "range");
	}
	const bool used_default_name = requested_name.empty ();

	const Temporal::timepos_t start_where (start_sample);
	const Temporal::timepos_t end_where (end_sample);
	ARDOUR::Location*         location = new ARDOUR::Location (session, start_where, end_where, marker_name, ARDOUR::Location::IsRangeMarker);

	session.begin_reversible_command ("add range marker");
	XMLNode& before = locations->get_state ();
	locations->add (location, true);
	XMLNode& after = locations->get_state ();
	session.add_command (new MementoCommand<ARDOUR::Locations> (*locations, &before, &after));
	session.commit_reversible_command ();

	std::string structured = range_added_json (*location, used_default_name, requested_name);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Range marker added\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_markers_set_auto_loop_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id, const std::string& tool_name)
{
	samplepos_t start_sample = 0;
	samplepos_t end_sample   = 0;
	std::string range_error;
	if (!parse_range_endpoints (root, "params.arguments", start_sample, end_sample, range_error)) {
		return jsonrpc_error (id, -32602, range_error);
	}
	if (end_sample <= start_sample) {
		return jsonrpc_error (id, -32602, "Auto-loop range must have positive length");
	}

	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return jsonrpc_error (id, -32602, "Session locations unavailable");
	}

	ARDOUR::Location* loop_loc = locations->auto_loop_location ();
	if (loop_loc &&
	    loop_loc->start_sample () == start_sample &&
	    loop_loc->end_sample () == end_sample &&
	    !loop_loc->is_hidden ()) {
		std::string       structured     = special_range_json (*loop_loc, "auto_loop");
		const std::string unchanged_text = (tool_name == "transport/loop_location") ? "Loop location unchanged" : "Auto-loop range unchanged";
		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + json_escape (unchanged_text) + "\"}],\"structuredContent\":" + structured + "}");
	}

	session.begin_reversible_command ("set auto loop range");

	if (!loop_loc) {
		const Temporal::timepos_t start_where (start_sample);
		const Temporal::timepos_t end_where (end_sample);
		ARDOUR::Location*         loc    = new ARDOUR::Location (session, start_where, end_where, "Loop", ARDOUR::Location::IsAutoLoop);
		XMLNode&                  before = locations->get_state ();
		locations->add (loc, true);
		session.set_auto_loop_location (loc);
		XMLNode& after = locations->get_state ();
		session.add_command (new MementoCommand<ARDOUR::Locations> (*locations, &before, &after));
		loop_loc = loc;
	} else {
		XMLNode& before = loop_loc->get_state ();
		loop_loc->set_hidden (false, 0);
		loop_loc->set (Temporal::timepos_t (start_sample), Temporal::timepos_t (end_sample));
		XMLNode& after = loop_loc->get_state ();
		session.add_command (new MementoCommand<ARDOUR::Location> (*loop_loc, &before, &after));
	}

	session.commit_reversible_command ();

	std::string       structured   = special_range_json (*loop_loc, "auto_loop");
	const std::string updated_text = (tool_name == "transport/loop_location") ? "Loop location updated" : "Auto-loop range updated";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + json_escape (updated_text) + "\"}],\"structuredContent\":" + structured + "}");
}

static std::string
handle_markers_hide_auto_loop_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const bool hidden = root.get<bool> ("params.arguments.hidden", true);

	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return jsonrpc_error (id, -32602, "Session locations unavailable");
	}

	ARDOUR::Location* loop_loc = locations->auto_loop_location ();
	if (!loop_loc) {
		return jsonrpc_error (id, -32602, "Auto-loop range not set");
	}

	if (loop_loc->is_hidden () == hidden) {
		std::string structured = special_range_json (*loop_loc, "auto_loop");
		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Auto-loop range visibility unchanged\"}],\"structuredContent\":") + structured + "}");
	}

	session.begin_reversible_command (hidden ? "hide auto loop range" : "show auto loop range");
	XMLNode& before = loop_loc->get_state ();
	loop_loc->set_hidden (hidden, 0);
	XMLNode& after = loop_loc->get_state ();
	session.add_command (new MementoCommand<ARDOUR::Location> (*loop_loc, &before, &after));
	session.commit_reversible_command ();

	std::string structured = special_range_json (*loop_loc, "auto_loop");
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Auto-loop range visibility updated\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_markers_set_auto_punch_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	samplepos_t start_sample = 0;
	samplepos_t end_sample   = 0;
	std::string range_error;
	if (!parse_range_endpoints (root, "params.arguments", start_sample, end_sample, range_error)) {
		return jsonrpc_error (id, -32602, range_error);
	}
	if (end_sample <= start_sample) {
		return jsonrpc_error (id, -32602, "Auto-punch range must have positive length");
	}

	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return jsonrpc_error (id, -32602, "Session locations unavailable");
	}

	ARDOUR::Location* punch_loc = locations->auto_punch_location ();
	if (punch_loc &&
	    punch_loc->start_sample () == start_sample &&
	    punch_loc->end_sample () == end_sample &&
	    !punch_loc->is_hidden ()) {
		std::string structured = special_range_json (*punch_loc, "auto_punch");
		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Auto-punch range unchanged\"}],\"structuredContent\":") + structured + "}");
	}

	session.begin_reversible_command ("set auto punch range");

	if (!punch_loc) {
		const Temporal::timepos_t start_where (start_sample);
		const Temporal::timepos_t end_where (end_sample);
		ARDOUR::Location*         loc    = new ARDOUR::Location (session, start_where, end_where, "Punch", ARDOUR::Location::IsAutoPunch);
		XMLNode&                  before = locations->get_state ();
		locations->add (loc, true);
		session.set_auto_punch_location (loc);
		XMLNode& after = locations->get_state ();
		session.add_command (new MementoCommand<ARDOUR::Locations> (*locations, &before, &after));
		punch_loc = loc;
	} else {
		XMLNode& before = punch_loc->get_state ();
		punch_loc->set_hidden (false, 0);
		punch_loc->set (Temporal::timepos_t (start_sample), Temporal::timepos_t (end_sample));
		XMLNode& after = punch_loc->get_state ();
		session.add_command (new MementoCommand<ARDOUR::Location> (*punch_loc, &before, &after));
	}

	session.commit_reversible_command ();

	std::string structured = special_range_json (*punch_loc, "auto_punch");
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Auto-punch range updated\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_markers_hide_auto_punch_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const bool hidden = root.get<bool> ("params.arguments.hidden", true);

	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return jsonrpc_error (id, -32602, "Session locations unavailable");
	}

	ARDOUR::Location* punch_loc = locations->auto_punch_location ();
	if (!punch_loc) {
		return jsonrpc_error (id, -32602, "Auto-punch range not set");
	}

	if (punch_loc->is_hidden () == hidden) {
		std::string structured = special_range_json (*punch_loc, "auto_punch");
		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Auto-punch range visibility unchanged\"}],\"structuredContent\":") + structured + "}");
	}

	session.begin_reversible_command (hidden ? "hide auto punch range" : "show auto punch range");
	XMLNode& before = punch_loc->get_state ();
	punch_loc->set_hidden (hidden, 0);
	XMLNode& after = punch_loc->get_state ();
	session.add_command (new MementoCommand<ARDOUR::Location> (*punch_loc, &before, &after));
	session.commit_reversible_command ();

	std::string structured = special_range_json (*punch_loc, "auto_punch");
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Auto-punch range visibility updated\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_markers_delete_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::optional<std::string> location_id_opt = get_optional_std<std::string> (root, "params.arguments.locationId");
	const std::optional<std::string> name_opt        = get_optional_std<std::string> (root, "params.arguments.name");
	const std::optional<int64_t>     sample_opt      = get_optional_std<int64_t> (root, "params.arguments.sample");
	const std::string                location_id     = location_id_opt ? *location_id_opt : std::string ();
	const std::string                name            = name_opt ? *name_opt : std::string ();

	if (location_id.empty () && name.empty ()) {
		return jsonrpc_error (id, -32602, "Provide one of: locationId or name");
	}
	if (sample_opt && *sample_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid sample (expected >= 0)");
	}

	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return jsonrpc_error (id, -32602, "Session locations unavailable");
	}

	std::string       resolve_error;
	ARDOUR::Location* target = resolve_marker_location (*locations, location_id, name, sample_opt, resolve_error);
	if (!target) {
		return jsonrpc_error (id, -32602, resolve_error);
	}

	const std::string             removed_id           = target->id ().to_s ();
	const std::string             removed_name         = target->name ();
	const samplepos_t             removed_start_sample = target->start_sample ();
	const samplepos_t             removed_end_sample   = target->end_sample ();
	const ARDOUR::Location::Flags removed_flags        = target->flags ();

	session.begin_reversible_command ("delete marker");
	XMLNode& before = locations->get_state ();
	locations->remove (target);
	XMLNode& after = locations->get_state ();
	session.add_command (new MementoCommand<ARDOUR::Locations> (*locations, &before, &after));
	session.commit_reversible_command ();

	std::string structured = marker_deleted_json (removed_id, removed_name, removed_start_sample, removed_end_sample, removed_flags);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Marker/range deleted\"}],\"structuredContent\":") + structured + "}");
}

static std::string
handle_markers_rename_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const std::optional<std::string> location_id_opt = get_optional_std<std::string> (root, "params.arguments.locationId");
	const std::optional<std::string> name_opt        = get_optional_std<std::string> (root, "params.arguments.name");
	const std::optional<int64_t>     sample_opt      = get_optional_std<int64_t> (root, "params.arguments.sample");
	const std::string                new_name        = root.get<std::string> ("params.arguments.newName", "");
	const std::string                location_id     = location_id_opt ? *location_id_opt : std::string ();
	const std::string                name            = name_opt ? *name_opt : std::string ();

	if (new_name.empty ()) {
		return jsonrpc_error (id, -32602, "Missing newName");
	}
	if (location_id.empty () && name.empty ()) {
		return jsonrpc_error (id, -32602, "Provide one of: locationId or name");
	}
	if (sample_opt && *sample_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid sample (expected >= 0)");
	}

	ARDOUR::Locations* locations = session.locations ();
	if (!locations) {
		return jsonrpc_error (id, -32602, "Session locations unavailable");
	}

	std::string       resolve_error;
	ARDOUR::Location* target = resolve_marker_location (*locations, location_id, name, sample_opt, resolve_error);
	if (!target) {
		return jsonrpc_error (id, -32602, resolve_error);
	}

	const std::string             renamed_id          = target->id ().to_s ();
	const std::string             old_name            = target->name ();
	const samplepos_t             marker_start_sample = target->start_sample ();
	const samplepos_t             marker_end_sample   = target->end_sample ();
	const ARDOUR::Location::Flags marker_flags        = target->flags ();

	session.begin_reversible_command ("rename marker");
	XMLNode& before = locations->get_state ();
	target->set_name (new_name);
	XMLNode& after = locations->get_state ();
	session.add_command (new MementoCommand<ARDOUR::Locations> (*locations, &before, &after));
	session.commit_reversible_command ();

	std::string structured = marker_renamed_json (renamed_id, old_name, target->name (), marker_start_sample, marker_end_sample, marker_flags);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Marker/range renamed\"}],\"structuredContent\":") + structured + "}");
}

static bool
dispatch_markers_tool_call (ARDOUR::Session& session, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "markers/list") {
		response = handle_markers_list_tool (session, id);
		return true;
	}
	if (tool_name == "markers/add") {
		response = handle_markers_add_tool (session, root, id);
		return true;
	}
	if (tool_name == "markers/add_range") {
		response = handle_markers_add_range_tool (session, root, id);
		return true;
	}
	if (tool_name == "markers/set_auto_loop" || tool_name == "transport/loop_location") {
		response = handle_markers_set_auto_loop_tool (session, root, id, tool_name);
		return true;
	}
	if (tool_name == "markers/hide_auto_loop") {
		response = handle_markers_hide_auto_loop_tool (session, root, id);
		return true;
	}
	if (tool_name == "markers/set_auto_punch") {
		response = handle_markers_set_auto_punch_tool (session, root, id);
		return true;
	}
	if (tool_name == "markers/hide_auto_punch") {
		response = handle_markers_hide_auto_punch_tool (session, root, id);
		return true;
	}
	if (tool_name == "markers/delete") {
		response = handle_markers_delete_tool (session, root, id);
		return true;
	}
	if (tool_name == "markers/rename") {
		response = handle_markers_rename_tool (session, root, id);
		return true;
	}

	return false;
}

static std::string
handle_tracks_list_tool (ARDOUR::Session& session, const pt::ptree& root, const std::string& id)
{
	const bool  include_hidden = root.get<bool> ("params.arguments.includeHidden", false);
	std::string structured     = tracks_list_json (session, include_hidden);
	std::string text           = tracks_list_text (session, include_hidden);
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + json_escape (text) + "\"}],\"structuredContent\":" + structured + "}");
}

static std::string
handle_tracks_add_or_buses_add_tool (ARDOUR::Session& session, const std::string& tool_name, const pt::ptree& root, const std::string& id)
{
	const bool        add_tracks          = (tool_name == "tracks/add");
	const std::string route_kind          = root.get<std::string> ("params.arguments.type", "audio");
	const int64_t     count_in            = root.get<int64_t> ("params.arguments.count", 1);
	const std::string name_template       = root.get<std::string> ("params.arguments.name", "");
	const bool        has_input_channels  = root.get_child_optional ("params.arguments.inputChannels").is_initialized ();
	const bool        has_output_channels = root.get_child_optional ("params.arguments.outputChannels").is_initialized ();
	const int64_t     input_channels_in   = root.get<int64_t> ("params.arguments.inputChannels", 2);
	const int64_t     output_channels_in  = root.get<int64_t> ("params.arguments.outputChannels", 2);
	const bool        strict_io           = root.get<bool> ("params.arguments.strictIo", false);
	const std::string insert_mode         = root.get<std::string> ("params.arguments.insert", "end");
	const std::string relative_to_id      = root.get<std::string> ("params.arguments.relativeToId", "");

	if (count_in < 1 || count_in > 256) {
		return jsonrpc_error (id, -32602, "Invalid count (expected 1..256)");
	}
	const uint32_t count = (uint32_t)count_in;

	if (insert_mode != "end" && insert_mode != "before" && insert_mode != "after") {
		return jsonrpc_error (id, -32602, "Invalid insert mode (expected: end, before, after)");
	}

	ARDOUR::PresentationInfo::order_t insert_order = ARDOUR::PresentationInfo::max_order;
	std::shared_ptr<ARDOUR::Route>    relative_route;
	bool                              relative_from_selection = false;
	ARDOUR::PresentationInfo::order_t relative_order          = 0;

	if (insert_mode != "end") {
		if (!relative_to_id.empty ()) {
			relative_route = route_by_mcp_id (session, relative_to_id);
			if (!relative_route) {
				return jsonrpc_error (id, -32602, "relativeToId route not found");
			}
		} else {
			relative_route          = std::dynamic_pointer_cast<ARDOUR::Route> (session.selection ().first_selected_stripable ());
			relative_from_selection = true;
			if (!relative_route) {
				return jsonrpc_error (id, -32602, "No selected route; provide relativeToId or select a route");
			}
		}

		relative_order = relative_route->presentation_info ().order ();
		insert_order   = relative_order + (insert_mode == "after" ? 1 : 0);
	}

	ARDOUR::RouteList created_routes;
	int               resolved_input_channels  = 0;
	int               resolved_output_channels = 0;

	if (route_kind == "audio") {
		if (input_channels_in < 1 || input_channels_in > 1024 || output_channels_in < 1 || output_channels_in > 1024) {
			return jsonrpc_error (id, -32602, "Invalid audio channel count (expected 1..1024)");
		}

		const int input_channels  = (int)input_channels_in;
		int       output_channels = (int)output_channels_in;
		resolved_input_channels   = input_channels;
		resolved_output_channels  = output_channels;

		if (add_tracks && input_channels == 1 && output_channels == 1 && !strict_io) {
			/* Match UI mono-track behavior (mono in, stereo out) so pan is available. */
			output_channels          = 2;
			resolved_output_channels = output_channels;
		}

		if (add_tracks) {
			std::list<std::shared_ptr<ARDOUR::AudioTrack>> tracks = session.new_audio_track (
			    input_channels,
			    output_channels,
			    std::shared_ptr<ARDOUR::RouteGroup> (),
			    count,
			    name_template,
			    insert_order,
			    ARDOUR::Normal,
			    true,
			    false);
			for (std::list<std::shared_ptr<ARDOUR::AudioTrack>>::const_iterator it = tracks.begin (); it != tracks.end (); ++it) {
				if (*it) {
					created_routes.push_back (*it);
				}
			}
		} else {
			created_routes = session.new_audio_route (
			    input_channels,
			    output_channels,
			    std::shared_ptr<ARDOUR::RouteGroup> (),
			    count,
			    name_template,
			    ARDOUR::PresentationInfo::AudioBus,
			    insert_order);
		}
	} else if (route_kind == "midi") {
		if (add_tracks) {
			const ARDOUR::ChanCount                       midi_io (ARDOUR::DataType::MIDI, 1);
			std::list<std::shared_ptr<ARDOUR::MidiTrack>> tracks = session.new_midi_track (
			    midi_io,
			    midi_io,
			    strict_io,
			    std::shared_ptr<ARDOUR::PluginInfo> (),
			    static_cast<ARDOUR::Plugin::PresetRecord*> (0),
			    std::shared_ptr<ARDOUR::RouteGroup> (),
			    count,
			    name_template,
			    insert_order,
			    ARDOUR::Normal,
			    true,
			    false);
			for (std::list<std::shared_ptr<ARDOUR::MidiTrack>>::const_iterator it = tracks.begin (); it != tracks.end (); ++it) {
				if (*it) {
					created_routes.push_back (*it);
				}
			}
		} else {
			created_routes = session.new_midi_route (
			    std::shared_ptr<ARDOUR::RouteGroup> (),
			    count,
			    name_template,
			    strict_io,
			    std::shared_ptr<ARDOUR::PluginInfo> (),
			    static_cast<ARDOUR::Plugin::PresetRecord*> (0),
			    ARDOUR::PresentationInfo::MidiBus,
			    insert_order);
		}
	} else {
		return jsonrpc_error (id, -32602, "Invalid type (expected: audio or midi)");
	}

	if (created_routes.empty ()) {
		return jsonrpc_error (id, -32000, add_tracks ? "Failed to add track(s)" : "Failed to add bus(es)");
	}

	std::ostringstream structured;
	structured << "{\"kind\":\"" << (add_tracks ? "track" : "bus") << "\""
	           << ",\"type\":\"" << json_escape (route_kind) << "\"";
	if (route_kind == "audio") {
		structured << ",\"io\":{"
		           << "\"requestedInputChannels\":" << (has_input_channels ? std::to_string ((int)input_channels_in) : "null")
		           << ",\"requestedOutputChannels\":" << (has_output_channels ? std::to_string ((int)output_channels_in) : "null")
		           << ",\"resolvedInputChannels\":" << resolved_input_channels
		           << ",\"resolvedOutputChannels\":" << resolved_output_channels
		           << "}";
	}
	structured
	    << ",\"insert\":{\"mode\":\"" << json_escape (insert_mode) << "\"";
	if (insert_mode == "end") {
		structured << ",\"order\":\"end\""
		           << ",\"relativeToId\":null"
		           << ",\"relativeToName\":null"
		           << ",\"relativeFromSelection\":false";
	} else {
		structured << ",\"order\":" << insert_order
		           << ",\"relativeToId\":\"" << json_escape (relative_route->id ().to_s ()) << "\""
		           << ",\"relativeToName\":\"" << json_escape (relative_route->name ()) << "\""
		           << ",\"relativeOrder\":" << relative_order
		           << ",\"relativeFromSelection\":" << (relative_from_selection ? "true" : "false");
	}
	structured << "}"
	           << ",\"created\":" << route_list_json (created_routes)
	           << ",\"transport\":" << transport_state_json (session)
	           << "}";
	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + (add_tracks ? "Track(s) added" : "Bus(es) added") + "\"}],\"structuredContent\":" + structured.str () + "}");
}

static bool
dispatch_tracks_tool_call (ARDOUR::Session& session, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "tracks/list") {
		response = handle_tracks_list_tool (session, root, id);
		return true;
	}
	if (tool_name == "tracks/add" || tool_name == "buses/add") {
		response = handle_tracks_add_or_buses_add_tool (session, tool_name, root, id);
		return true;
	}

	return false;
}

static std::string
handle_plugin_tool_call (ARDOUR::Session& session, PBD::EventLoop* event_loop, const std::string& tool_name, const pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session    = session;
	PBD::EventLoop*  _event_loop = event_loop;

	if (tool_name == "plugin/list_available") {
		if (hx_plugin_scan_in_progress ()) {
			return jsonrpc_error (id, -32000, "Plug-in scan in progress");
		}
		const std::string search           = root.get<std::string> ("params.arguments.search", "");
		const std::string type_token       = root.get<std::string> ("params.arguments.type", "");
		const bool        include_hidden   = root.get<bool> ("params.arguments.includeHidden", false);
		const bool        include_internal = root.get<bool> ("params.arguments.includeInternal", false);

		std::optional<ARDOUR::PluginType> type_filter;
		if (!type_token.empty ()) {
			ARDOUR::PluginType parsed_type;
			if (!parse_plugin_type_token (type_token, parsed_type)) {
				return jsonrpc_error (id, -32602, "Invalid type filter");
			}
			type_filter = parsed_type;
		}

		ARDOUR::PluginManager& manager      = ARDOUR::PluginManager::instance ();
		const std::string      search_lower = lower_ascii (search);

		std::ostringstream plugins;
		plugins << "[";
		bool   first = true;
		size_t count = 0;

		append_plugin_catalog_entries_json (
		    plugins,
		    manager.windows_vst_plugin_info (),
		    manager,
		    search_lower,
		    type_filter,
		    include_hidden,
		    include_internal,
		    first,
		    count);
		append_plugin_catalog_entries_json (
		    plugins,
		    manager.lxvst_plugin_info (),
		    manager,
		    search_lower,
		    type_filter,
		    include_hidden,
		    include_internal,
		    first,
		    count);
		append_plugin_catalog_entries_json (
		    plugins,
		    manager.mac_vst_plugin_info (),
		    manager,
		    search_lower,
		    type_filter,
		    include_hidden,
		    include_internal,
		    first,
		    count);
		append_plugin_catalog_entries_json (
		    plugins,
		    manager.vst3_plugin_info (),
		    manager,
		    search_lower,
		    type_filter,
		    include_hidden,
		    include_internal,
		    first,
		    count);
		append_plugin_catalog_entries_json (
		    plugins,
		    manager.au_plugin_info (),
		    manager,
		    search_lower,
		    type_filter,
		    include_hidden,
		    include_internal,
		    first,
		    count);
		append_plugin_catalog_entries_json (
		    plugins,
		    manager.ladspa_plugin_info (),
		    manager,
		    search_lower,
		    type_filter,
		    include_hidden,
		    include_internal,
		    first,
		    count);
		append_plugin_catalog_entries_json (
		    plugins,
		    manager.lv2_plugin_info (),
		    manager,
		    search_lower,
		    type_filter,
		    include_hidden,
		    include_internal,
		    first,
		    count);
		append_plugin_catalog_entries_json (
		    plugins,
		    manager.lua_plugin_info (),
		    manager,
		    search_lower,
		    type_filter,
		    include_hidden,
		    include_internal,
		    first,
		    count);
		plugins << "]";

		std::ostringstream structured;
		structured << "{\"count\":" << count
		           << ",\"filters\":{\"search\":\"" << json_escape (search) << "\"";
		if (type_filter) {
			structured << ",\"type\":\"" << json_escape (plugin_type_token (*type_filter)) << "\"";
		} else {
			structured << ",\"type\":null";
		}
		structured << ",\"includeHidden\":" << (include_hidden ? "true" : "false")
		           << ",\"includeInternal\":" << (include_internal ? "true" : "false")
		           << "},\"plugins\":" << plugins.str ()
		           << "}";

		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Available plugins listed\"}],\"structuredContent\":") + structured.str () + "}");
	}

	if (tool_name == "plugin/add") {
		if (hx_plugin_scan_in_progress ()) {
			return jsonrpc_error (id, -32000, "Plug-in scan in progress");
		}
		const std::string            route_id     = root.get<std::string> ("params.arguments.id", "");
		const std::string            plugin_id    = root.get<std::string> ("params.arguments.pluginId", "");
		const std::string            unique_id    = root.get<std::string> ("params.arguments.uniqueId", "");
		const std::string            type_token   = root.get<std::string> ("params.arguments.type", "");
		const std::optional<int64_t> position_opt = get_optional_std<int64_t> (root, "params.arguments.position");
		const std::optional<bool>    enabled_opt  = get_optional_std<bool> (root, "params.arguments.enabled");

		if (route_id.empty ()) {
			return jsonrpc_error (id, -32602, "Missing route id");
		}
		if (plugin_id.empty () && unique_id.empty ()) {
			return jsonrpc_error (id, -32602, "Provide pluginId or uniqueId");
		}
		if (position_opt && *position_opt < 0) {
			return jsonrpc_error (id, -32602, "Invalid position (expected >= 0)");
		}

		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (_session, route_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Route not found");
		}

		ARDOUR::PluginManager& manager = ARDOUR::PluginManager::instance ();
		ARDOUR::PluginInfoPtr  info;
		std::string            resolve_error;
		if (!resolve_plugin_info_for_add (manager, plugin_id, type_token, unique_id, info, resolve_error)) {
			std::string scan_reason;
			if (hx_scan_failure_for_key (manager, unique_id, scan_reason) || hx_scan_failure_for_key (manager, plugin_id, scan_reason)) {
				return jsonrpc_error (id, -32000, "Plug-in failed out-of-process scan: " + scan_reason);
			}
			std::string bl_reason;
			if (manager.is_blocklisted (unique_id, &bl_reason) || manager.is_blocklisted (plugin_id, &bl_reason)) {
				return jsonrpc_error (id, -32000, "Plug-in is blocklisted: " + bl_reason);
			}
			return jsonrpc_error (id, -32602, resolve_error.empty () ? "Could not resolve plugin" : resolve_error);
		}

		{
			std::string bl_reason;
			if (manager.is_blocklisted (info->unique_id, &bl_reason) || manager.is_blocklisted (info->path, &bl_reason)) {
				return jsonrpc_error (id, -32000, "Plug-in is blocklisted: " + bl_reason);
			}
			std::string scan_reason;
			if (hx_scan_failure_for_key (manager, info->path, scan_reason) || hx_scan_failure_for_key (manager, info->unique_id, scan_reason)) {
				return jsonrpc_error (id, -32000, "Plug-in failed out-of-process scan: " + scan_reason);
			}
		}

		std::shared_ptr<ARDOUR::Processor> processor;
		std::string                        add_error;
		bool                               add_ok             = false;
		const bool                         activation_allowed = enabled_opt ? *enabled_opt : ARDOUR::Config->get_new_plugins_active ();

		auto perform_add = [&] () {
			struct LoadMarkerGuard {
				explicit LoadMarkerGuard (std::string const& uid) { ARDOUR::PluginManager::instance ().begin_plugin_load_marker (uid); }
				~LoadMarkerGuard () { ARDOUR::PluginManager::instance ().end_plugin_load_marker (); }
			} load_guard (info->unique_id);

			const ARDOUR::PluginPtr plugin = info->load (_session);
			if (!plugin) {
				add_error = "Failed to load plugin";
				return;
			}

			processor.reset (new ARDOUR::PluginInsert (_session, *route, plugin));
			ARDOUR::Route::ProcessorStreams err;

			/* Suppress interactive instrument setup prompts so Route::PluginSetup does
			 * not invoke GUI dialog code while handling MCP requests.
			 */
			ScopedInstrumentPromptDisable suppress_prompts;

			int rc = 0;
			if (position_opt) {
				rc = route->add_processor (processor, route->before_processor_for_index ((int)*position_opt), &err, activation_allowed);
			} else {
				rc = route->add_processor (processor, ARDOUR::PreFader, &err, activation_allowed);
			}
			if (rc != 0) {
				add_error = "Failed to add plugin to route";
				processor.reset ();
				return;
			}

			/* Explicitly honor enabled=false requests after insertion. */
			if (enabled_opt && !*enabled_opt) {
				processor->enable (false);
			}

			add_ok = true;
		};

#ifdef __APPLE__
		/* Some macOS plugins (Qt/Cocoa) require construction on the main/UI event loop.
		 * Keep behavior unchanged on other platforms for now.
		 */
		if (_event_loop) {
			std::mutex              add_mutex;
			std::condition_variable add_cv;
			bool                    add_done = false;

			/* Notify while holding the lock: once add_done is seen the waiter returns and add_cv (on its stack)
			 * is gone, so a notify after the unlock could touch a destroyed condition variable (seen as a
			 * SIGBUS in pthread_cond_signal on the event loop: 2 of the first 5 runs of devices3_engine_test, 0 of 8 after). */
			const bool queued = _event_loop->call_slot (MISSING_INVALIDATOR, [&] () {
				perform_add ();
				std::lock_guard<std::mutex> lk (add_mutex);
				add_done = true;
				add_cv.notify_one (); });

			if (queued) {
				std::unique_lock<std::mutex> lk (add_mutex);
				add_cv.wait (lk, [&] { return add_done; });
			} else {
				perform_add ();
			}
		} else {
			perform_add ();
		}
#else
		perform_add ();
#endif

		if (!add_ok || !processor) {
			return jsonrpc_error (id, -32000, add_error.empty () ? "Failed to add plugin to route" : add_error);
		}

		int inserted_index = -1;
		for (uint32_t i = 0;; ++i) {
			std::shared_ptr<ARDOUR::Processor> p = route->nth_plugin (i);
			if (!p) {
				break;
			}
			if (p == processor) {
				inserted_index = (int)i;
				break;
			}
		}

		std::ostringstream structured;
		structured << "{\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
		           << ",\"routeName\":\"" << json_escape (route->name ()) << "\""
		           << ",\"pluginIndex\":" << inserted_index
		           << ",\"plugin\":{\"pluginId\":\"" << json_escape (plugin_catalog_id (info)) << "\""
		           << ",\"type\":\"" << json_escape (plugin_type_token (info->type)) << "\""
		           << ",\"typeLabel\":\"" << json_escape (ARDOUR::PluginManager::plugin_type_name (info->type, false)) << "\""
		           << ",\"name\":\"" << json_escape (info->name) << "\""
		           << ",\"uniqueId\":\"" << json_escape (info->unique_id) << "\""
		           << ",\"enabled\":" << (processor->enabled () ? "true" : "false")
		           << ",\"active\":" << (processor->active () ? "true" : "false")
		           << "}"
		           << ",\"plugins\":" << plugin_list_json (route)
		           << "}";

		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Plugin added\"}],\"structuredContent\":") + structured.str () + "}");
	}

	if (tool_name == "plugin/get_description") {
		const std::string route_id     = root.get<std::string> ("params.arguments.id", "");
		const int         plugin_index = root.get<int> ("params.arguments.pluginIndex", -1);

		if (route_id.empty ()) {
			return jsonrpc_error (id, -32602, "Missing route id");
		}
		if (plugin_index < 0) {
			return jsonrpc_error (id, -32602, "Invalid pluginIndex (expected >= 0)");
		}

		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (_session, route_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Route not found");
		}

		std::string error_message;
		std::string structured = plugin_descriptor_json (route, plugin_index, &error_message);
		if (structured.empty ()) {
			return jsonrpc_error (id, -32602, error_message.empty () ? "Could not describe plugin" : error_message);
		}

		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Plugin descriptor\"}],\"structuredContent\":") + structured + "}");
	}

	if (tool_name == "plugin/set_parameter") {
		const std::string           route_id        = root.get<std::string> ("params.arguments.id", "");
		const int                   plugin_index    = root.get<int> ("params.arguments.pluginIndex", -1);
		const std::optional<int>    parameter_index = get_optional_std<int> (root, "params.arguments.parameterIndex");
		const std::optional<int>    control_id      = get_optional_std<int> (root, "params.arguments.controlId");
		const std::optional<double> value           = get_optional_std<double> (root, "params.arguments.value");
		const std::optional<double> interface_value = get_optional_std<double> (root, "params.arguments.interface");

		if (route_id.empty ()) {
			return jsonrpc_error (id, -32602, "Missing route id");
		}
		if (plugin_index < 0) {
			return jsonrpc_error (id, -32602, "Invalid pluginIndex (expected >= 0)");
		}
		if (!parameter_index && !control_id) {
			return jsonrpc_error (id, -32602, "Provide one of: parameterIndex or controlId");
		}
		if (parameter_index && control_id) {
			return jsonrpc_error (id, -32602, "Provide only one of: parameterIndex or controlId");
		}
		if (!value && !interface_value) {
			return jsonrpc_error (id, -32602, "Provide one of: value or interface");
		}
		if (value && interface_value) {
			return jsonrpc_error (id, -32602, "Provide only one of: value or interface");
		}
		if (parameter_index && *parameter_index < 0) {
			return jsonrpc_error (id, -32602, "Invalid parameterIndex (expected >= 0)");
		}
		if (control_id && *control_id < 0) {
			return jsonrpc_error (id, -32602, "Invalid controlId (expected >= 0)");
		}

		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (_session, route_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Route not found");
		}

		std::shared_ptr<ARDOUR::Processor> proc = route->nth_plugin (plugin_index);
		if (!proc) {
			return jsonrpc_error (id, -32602, "Plugin not found");
		}

		std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
		if (!pi) {
			return jsonrpc_error (id, -32602, "Processor is not a plugin");
		}

		std::shared_ptr<ARDOUR::Plugin> pip = pi->plugin ();
		if (!pip) {
			return jsonrpc_error (id, -32602, "Plugin instance unavailable");
		}

		bool     ok                       = false;
		uint32_t resolved_control_id      = 0;
		int      resolved_parameter_index = -1;

		if (parameter_index) {
			resolved_control_id = pip->nth_parameter ((uint32_t)*parameter_index, ok);
			if (!ok) {
				return jsonrpc_error (id, -32602, "parameterIndex out of range");
			}
			resolved_parameter_index = *parameter_index;
		} else {
			resolved_control_id = (uint32_t)*control_id;
			for (uint32_t ppi = 0; ppi < pip->parameter_count (); ++ppi) {
				const uint32_t cid = pip->nth_parameter (ppi, ok);
				if (!ok) {
					continue;
				}
				if (cid == resolved_control_id) {
					resolved_parameter_index = (int)ppi;
					break;
				}
			}
			if (resolved_parameter_index < 0) {
				return jsonrpc_error (id, -32602, "controlId not found");
			}
		}

		ARDOUR::ParameterDescriptor pd;
		if (pip->get_parameter_descriptor (resolved_control_id, pd) != 0) {
			return jsonrpc_error (id, -32602, "Could not read parameter descriptor");
		}
		if (!(pip->parameter_is_input (resolved_control_id) || pip->parameter_is_control (resolved_control_id))) {
			return jsonrpc_error (id, -32602, "Parameter is not writable");
		}

		std::shared_ptr<ARDOUR::AutomationControl> c =
		    pi->automation_control (Evoral::Parameter (ARDOUR::PluginAutomation, 0, resolved_control_id));
		if (!c) {
			return jsonrpc_error (id, -32602, "Parameter automation control not available");
		}

		double new_value = c->get_value ();
		if (interface_value) {
			if (!std::isfinite (*interface_value)) {
				return jsonrpc_error (id, -32602, "Invalid interface value");
			}
			/* Match OSC plugin-parameter flow: convert interface value through the automation control. */
			new_value = c->interface_to_internal (*interface_value);
		} else {
			if (!std::isfinite (*value)) {
				return jsonrpc_error (id, -32602, "Invalid parameter value");
			}
			new_value = *value;
		}
		if (!std::isfinite (new_value)) {
			return jsonrpc_error (id, -32602, "Parameter mapping produced invalid value");
		}

		/* Clamp to control bounds to match defensive handling used elsewhere in MCP tools. */
		new_value = std::max (c->lower (), std::min (c->upper (), new_value));
		hx_auto_touch_set_value (session, c, new_value, PBD::Controllable::NoGroup);

		const double current_value     = c->get_value ();
		const double current_interface = c->internal_to_interface (current_value);

		std::ostringstream structured;
		structured << "{\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
		           << ",\"routeName\":\"" << json_escape (route->name ()) << "\""
		           << ",\"pluginIndex\":" << plugin_index
		           << ",\"pluginName\":\"" << json_escape (proc->name ()) << "\""
		           << ",\"parameterIndex\":" << resolved_parameter_index
		           << ",\"controlId\":" << resolved_control_id
		           << ",\"label\":\"" << json_escape (pd.label) << "\""
		           << ",\"value\":" << current_value
		           << ",\"interface\":" << current_interface
		           << "}";

		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Plugin parameter updated\"}],\"structuredContent\":") + structured.str () + "}");
	}

	if (tool_name == "plugin/set_enabled") {
		const std::string         route_id     = root.get<std::string> ("params.arguments.id", "");
		const int                 plugin_index = root.get<int> ("params.arguments.pluginIndex", -1);
		const std::optional<bool> enabled      = get_optional_std<bool> (root, "params.arguments.enabled");

		if (route_id.empty ()) {
			return jsonrpc_error (id, -32602, "Missing route id");
		}
		if (plugin_index < 0) {
			return jsonrpc_error (id, -32602, "Invalid pluginIndex (expected >= 0)");
		}
		if (!enabled) {
			return jsonrpc_error (id, -32602, "Missing enabled boolean");
		}

		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (_session, route_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Route not found");
		}

		std::shared_ptr<ARDOUR::Processor> proc = route->nth_plugin (plugin_index);
		if (!proc) {
			return jsonrpc_error (id, -32602, "Plugin not found");
		}

		std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
		if (!pi) {
			return jsonrpc_error (id, -32602, "Processor is not a plugin");
		}

		/* Hypnomix control truth: use PluginInsert::enable() so plug-ins with an Enable/bypass port switch too. */
		pi->enable (*enabled);
		if (*enabled) {
			if (std::shared_ptr<ARDOUR::Plugin> pl = pi->plugin ()) {
				/* re-enabling clears a watchdog 'bypassed' entry, as PluginInsert::enable does */
				ARDOUR::PluginManager::instance ().clear_watchdog_bypassed_for (pl->unique_id ());
			}
		}

		std::ostringstream structured;
		structured << "{\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
		           << ",\"routeName\":\"" << json_escape (route->name ()) << "\""
		           << ",\"pluginIndex\":" << plugin_index
		           << ",\"pluginName\":\"" << json_escape (proc->name ()) << "\""
		           << ",\"requestedEnabled\":" << (*enabled ? "true" : "false")
		           << ",\"enabled\":" << (proc->enabled () ? "true" : "false")
		           << ",\"active\":" << (proc->active () ? "true" : "false")
		           << "}";

		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Plugin enabled state updated\"}],\"structuredContent\":") + structured.str () + "}");
	}

	if (tool_name == "plugin/remove") {
		const std::string route_id     = root.get<std::string> ("params.arguments.id", "");
		const int         plugin_index = root.get<int> ("params.arguments.pluginIndex", -1);

		if (route_id.empty ()) {
			return jsonrpc_error (id, -32602, "Missing route id");
		}
		if (plugin_index < 0) {
			return jsonrpc_error (id, -32602, "Invalid pluginIndex (expected >= 0)");
		}

		/* Hypnomix: run plugin/remove on the session's UI/event-loop thread so
		 * plug-ins with main-thread resources (e.g. LV2 UI/AppKit objects such
		 * as Cardinal FX) are deactivated, removed under the process lock, and
		 * have their last shared_ptr reference dropped on the main thread
		 * rather than the HTTP worker thread. */
		ARDOUR::Session* sess = &_session;
		return hx_run_on_ui (_event_loop, id, 30000, [sess, route_id, plugin_index, id] () -> std::string {
			const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, route_id);
			if (!route) {
				return jsonrpc_error (id, -32602, "Route not found");
			}

			std::shared_ptr<ARDOUR::Processor> proc = route->nth_plugin (plugin_index);
			if (!proc) {
				return jsonrpc_error (id, -32602, "Plugin not found");
			}

			const std::string removed_name    = proc->name ();
			const bool        removed_enabled = proc->enabled ();
			const bool        removed_active  = proc->active ();

			if (proc->active ()) {
				proc->deactivate ();
			}

			if (route->remove_processor (proc) != 0) {
				/* refused (e.g. recording, engine stopped): leave it as it was */
				if (removed_active) {
					proc->activate ();
				}
				return jsonrpc_error (id, -32000, "Failed to remove plugin");
			}

			proc.reset ();

			std::ostringstream structured;
			structured << "{\"removed\":true"
			           << ",\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
			           << ",\"routeName\":\"" << json_escape (route->name ()) << "\""
			           << ",\"pluginIndex\":" << plugin_index
			           << ",\"removedPlugin\":{\"name\":\"" << json_escape (removed_name) << "\""
			           << ",\"enabled\":" << (removed_enabled ? "true" : "false")
			           << ",\"active\":" << (removed_active ? "true" : "false")
			           << "}"
			           << ",\"plugins\":" << plugin_list_json (route)
			           << "}";

			return jsonrpc_result (
			    id,
			    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Plugin removed\"}],\"structuredContent\":") + structured.str () + "}");
		});
	}

	if (tool_name == "plugin/reorder") {
		const std::string route_id   = root.get<std::string> ("params.arguments.id", "");
		const int         from_index = root.get<int> ("params.arguments.fromIndex", -1);
		const int         to_index   = root.get<int> ("params.arguments.toIndex", -1);

		if (route_id.empty ()) {
			return jsonrpc_error (id, -32602, "Missing route id");
		}
		if (from_index < 0 || to_index < 0) {
			return jsonrpc_error (id, -32602, "Invalid fromIndex/toIndex (expected >= 0)");
		}

		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (_session, route_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Route not found");
		}

		std::vector<std::shared_ptr<ARDOUR::Processor>> all_processors;
		route->foreach_processor ([&all_processors] (std::weak_ptr<ARDOUR::Processor> wp) {
			std::shared_ptr<ARDOUR::Processor> p = wp.lock ();
			if (p) {
				all_processors.push_back (p);
			} });

		std::vector<std::shared_ptr<ARDOUR::Processor>> plugins;
		for (size_t i = 0; i < all_processors.size (); ++i) {
			if (std::dynamic_pointer_cast<ARDOUR::PluginInsert> (all_processors[i])) {
				plugins.push_back (all_processors[i]);
			}
		}

		if (from_index >= (int)plugins.size () || to_index >= (int)plugins.size ()) {
			return jsonrpc_error (id, -32602, "Plugin index out of range");
		}

		if (from_index == to_index) {
			std::ostringstream structured;
			structured << "{\"moved\":false"
			           << ",\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
			           << ",\"routeName\":\"" << json_escape (route->name ()) << "\""
			           << ",\"fromIndex\":" << from_index
			           << ",\"toIndex\":" << to_index
			           << ",\"plugins\":" << plugin_list_json (route)
			           << "}";
			return jsonrpc_result (
			    id,
			    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Plugin order unchanged\"}],\"structuredContent\":") + structured.str () + "}");
		}

		const std::shared_ptr<ARDOUR::Processor> moved_plugin = plugins[(size_t)from_index];
		const std::string                        moved_name   = moved_plugin->name ();
		plugins.erase (plugins.begin () + from_index);
		plugins.insert (plugins.begin () + to_index, moved_plugin);

		ARDOUR::Route::ProcessorList reordered_all;
		size_t                       plugin_cursor = 0;
		for (size_t i = 0; i < all_processors.size (); ++i) {
			if (std::dynamic_pointer_cast<ARDOUR::PluginInsert> (all_processors[i])) {
				reordered_all.push_back (plugins[plugin_cursor++]);
			} else {
				reordered_all.push_back (all_processors[i]);
			}
		}

		if (route->reorder_processors (reordered_all) != 0) {
			return jsonrpc_error (id, -32000, "Failed to reorder plugins");
		}

		int        resolved_to_index = -1;
		const bool settled           = wait_for_plugin_index (route, moved_plugin, to_index, 500, resolved_to_index);
		const bool moved             = resolved_to_index >= 0 && resolved_to_index != from_index;
		const bool reached_target    = resolved_to_index == to_index;

		std::ostringstream structured;
		structured << "{\"moved\":" << (moved ? "true" : "false")
		           << ",\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
		           << ",\"routeName\":\"" << json_escape (route->name ()) << "\""
		           << ",\"pluginName\":\"" << json_escape (moved_name) << "\""
		           << ",\"fromIndex\":" << from_index
		           << ",\"toIndex\":" << to_index
		           << ",\"settled\":" << (settled ? "true" : "false")
		           << ",\"reachedTarget\":" << (reached_target ? "true" : "false")
		           << ",\"resolvedToIndex\":" << resolved_to_index
		           << ",\"plugins\":" << plugin_list_json (route)
		           << "}";

		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + (reached_target ? "Plugin order updated" : (moved ? "Plugin order changed" : "Plugin order unchanged")) + "\"}],\"structuredContent\":" + structured.str () + "}");
	}

	if (tool_name == "plugin/set_position") {
		const std::string         route_id       = root.get<std::string> ("params.arguments.id", "");
		const int                 plugin_index   = root.get<int> ("params.arguments.pluginIndex", -1);
		const std::optional<bool> post_fader_opt = get_optional_std<bool> (root, "params.arguments.postFader");

		if (route_id.empty ()) {
			return jsonrpc_error (id, -32602, "Missing route id");
		}
		if (plugin_index < 0) {
			return jsonrpc_error (id, -32602, "Invalid pluginIndex (expected >= 0)");
		}
		if (!post_fader_opt) {
			return jsonrpc_error (id, -32602, "Missing postFader boolean");
		}

		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (_session, route_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Route not found");
		}

		const std::shared_ptr<ARDOUR::Processor> moved_plugin = route->nth_plugin ((uint32_t)plugin_index);
		if (!moved_plugin) {
			return jsonrpc_error (id, -32602, "Plugin not found");
		}

		const bool requested_post_fader = *post_fader_opt;
		const bool current_post_fader   = !moved_plugin->get_pre_fader ();
		if (requested_post_fader == current_post_fader) {
			std::ostringstream structured;
			structured << "{\"moved\":false"
			           << ",\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
			           << ",\"routeName\":\"" << json_escape (route->name ()) << "\""
			           << ",\"pluginIndex\":" << plugin_index
			           << ",\"pluginName\":\"" << json_escape (moved_plugin->name ()) << "\""
			           << ",\"preFader\":" << (moved_plugin->get_pre_fader () ? "true" : "false")
			           << ",\"postFader\":" << (moved_plugin->get_pre_fader () ? "false" : "true")
			           << ",\"plugins\":" << plugin_list_json (route)
			           << "}";
			return jsonrpc_result (
			    id,
			    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Plugin placement unchanged\"}],\"structuredContent\":") + structured.str () + "}");
		}

		std::vector<std::shared_ptr<ARDOUR::Processor>> all_processors;
		route->foreach_processor ([&all_processors] (std::weak_ptr<ARDOUR::Processor> wp) {
			std::shared_ptr<ARDOUR::Processor> p = wp.lock ();
			if (p) {
				all_processors.push_back (p);
			} });

		std::vector<std::shared_ptr<ARDOUR::Processor>>::iterator it =
		    std::find (all_processors.begin (), all_processors.end (), moved_plugin);
		if (it == all_processors.end ()) {
			return jsonrpc_error (id, -32000, "Plugin disappeared before reorder");
		}
		all_processors.erase (it);

		size_t insert_pos = all_processors.size ();
		if (requested_post_fader) {
			const std::shared_ptr<ARDOUR::Processor> main_outs = route->main_outs ();
			if (main_outs) {
				for (size_t i = 0; i < all_processors.size (); ++i) {
					if (all_processors[i] == main_outs) {
						insert_pos = i;
						break;
					}
				}
			}
		} else {
			insert_pos                                   = 0;
			const std::shared_ptr<ARDOUR::Processor> amp = route->amp ();
			if (amp) {
				for (size_t i = 0; i < all_processors.size (); ++i) {
					if (all_processors[i] == amp) {
						insert_pos = i;
						break;
					}
				}
			}
		}
		all_processors.insert (all_processors.begin () + insert_pos, moved_plugin);

		ARDOUR::Route::ProcessorList reordered_all;
		for (size_t i = 0; i < all_processors.size (); ++i) {
			reordered_all.push_back (all_processors[i]);
		}

		if (route->reorder_processors (reordered_all) != 0) {
			return jsonrpc_error (id, -32000, "Failed to update plugin placement");
		}

		int        resolved_index      = -1;
		bool       resolved_post_fader = !moved_plugin->get_pre_fader ();
		const bool settled             = wait_for_plugin_post_fader (
                    route,
                    moved_plugin,
                    requested_post_fader,
                    500,
                    resolved_index,
                    resolved_post_fader);
		const bool moved          = (resolved_post_fader != current_post_fader);
		const bool reached_target = (resolved_post_fader == requested_post_fader);

		std::ostringstream structured;
		structured << "{\"moved\":" << (moved ? "true" : "false")
		           << ",\"id\":\"" << json_escape (route->id ().to_s ()) << "\""
		           << ",\"routeName\":\"" << json_escape (route->name ()) << "\""
		           << ",\"pluginIndex\":" << plugin_index
		           << ",\"resolvedPluginIndex\":" << resolved_index
		           << ",\"pluginName\":\"" << json_escape (moved_plugin->name ()) << "\""
		           << ",\"requestedPostFader\":" << (requested_post_fader ? "true" : "false")
		           << ",\"settled\":" << (settled ? "true" : "false")
		           << ",\"reachedTarget\":" << (reached_target ? "true" : "false")
		           << ",\"preFader\":" << (resolved_post_fader ? "false" : "true")
		           << ",\"postFader\":" << (resolved_post_fader ? "true" : "false")
		           << ",\"plugins\":" << plugin_list_json (route)
		           << "}";

		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + (reached_target ? "Plugin placement updated" : (moved ? "Plugin placement changed" : "Plugin placement unchanged")) + "\"}],\"structuredContent\":" + structured.str () + "}");
	}

	return std::string ();
}

static bool
dispatch_plugin_tool_call (ARDOUR::Session& session, PBD::EventLoop* event_loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	response = handle_plugin_tool_call (session, event_loop, tool_name, root, id);
	return !response.empty ();
}

static std::string
handle_midi_region_add_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session = session;

	const std::string track_id       = root.get<std::string> ("params.arguments.trackId", "");
	const std::string requested_name = root.get<std::string> ("params.arguments.name", "");

	if (track_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing trackId");
	}

	const std::shared_ptr<ARDOUR::Route>     route      = route_by_mcp_id (_session, track_id);
	const std::shared_ptr<ARDOUR::Track>     track      = std::dynamic_pointer_cast<ARDOUR::Track> (route);
	const std::shared_ptr<ARDOUR::MidiTrack> midi_track = std::dynamic_pointer_cast<ARDOUR::MidiTrack> (track);
	if (!midi_track) {
		return jsonrpc_error (id, -32602, "trackId is not a MIDI track");
	}

	samplepos_t start_sample = 0;
	samplepos_t end_sample   = 0;
	std::string range_error;
	if (!parse_range_endpoints (root, "params.arguments", start_sample, end_sample, range_error)) {
		return jsonrpc_error (id, -32602, range_error);
	}
	if (end_sample <= start_sample) {
		return jsonrpc_error (id, -32602, "Invalid range: end must be greater than start");
	}

	const std::shared_ptr<ARDOUR::Playlist> playlist = midi_track->playlist ();
	if (!playlist) {
		return jsonrpc_error (id, -32602, "Track has no playlist");
	}

	const Temporal::timepos_t start_pos (start_sample);
	const Temporal::timepos_t end_pos (end_sample);
	const Temporal::timecnt_t region_length = start_pos.distance (end_pos);
	if (region_length.samples () <= 0) {
		return jsonrpc_error (id, -32602, "Invalid region length");
	}

	std::shared_ptr<ARDOUR::MidiSource> midi_src;
	try {
		midi_src = _session.create_midi_source_by_stealing_name (track);
	} catch (...) {
		midi_src.reset ();
	}
	if (!midi_src) {
		return jsonrpc_error (id, -32000, "Failed to create MIDI source");
	}

	midi_track->mpe_prepare_source (midi_src); /* Hypnomix MPE: Discrete bend, pressure, CC 74 on an MPE track */

	ARDOUR::SourceList srcs;
	srcs.push_back (std::dynamic_pointer_cast<ARDOUR::Source> (midi_src));
	if (srcs.empty () || !srcs.front ()) {
		return jsonrpc_error (id, -32000, "Failed to resolve MIDI source");
	}

	const Temporal::timecnt_t source_start (Temporal::BeatTime); /* zero beats */

	PBD::PropertyList whole_file_props;
	whole_file_props.add (ARDOUR::Properties::start, source_start);
	whole_file_props.add (ARDOUR::Properties::length, region_length);
	whole_file_props.add (ARDOUR::Properties::automatic, true);
	whole_file_props.add (ARDOUR::Properties::whole_file, true);
	whole_file_props.add (ARDOUR::Properties::name, PBD::basename_nosuffix (midi_src->name ()));
	whole_file_props.add (ARDOUR::Properties::opaque, _session.config.get_draw_opaque_midi_regions ());

	std::shared_ptr<ARDOUR::Region> whole_file_region = ARDOUR::RegionFactory::create (srcs, whole_file_props);
	if (!whole_file_region) {
		return jsonrpc_error (id, -32000, "Failed to create whole-file MIDI region");
	}

	PBD::PropertyList playlist_region_props;
	if (requested_name.empty ()) {
		playlist_region_props.add (ARDOUR::Properties::name, whole_file_region->name ());
	} else {
		playlist_region_props.add (ARDOUR::Properties::name, requested_name);
	}

	std::shared_ptr<ARDOUR::Region> region = ARDOUR::RegionFactory::create (whole_file_region, playlist_region_props);
	if (!region) {
		return jsonrpc_error (id, -32000, "Failed to create MIDI playlist region");
	}

	_session.begin_reversible_command ("add midi region");
	playlist->clear_changes ();
	playlist->clear_owned_changes ();
	region->set_position (start_pos);
	playlist->add_region (region, start_pos, 1.0, false);
	playlist->rdiff_and_add_command (&_session);
	_session.commit_reversible_command ();

	std::ostringstream structured;
	structured << "{\"created\":" << midi_region_json (region, track)
	           << ",\"usedDefaultName\":" << (requested_name.empty () ? "true" : "false");
	if (requested_name.empty ()) {
		structured << ",\"requestedName\":null";
	} else {
		structured << ",\"requestedName\":\"" << json_escape (requested_name) << "\"";
	}
	structured << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"MIDI region added\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_midi_note_add_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session = session;

	const std::string region_id = root.get<std::string> ("params.arguments.regionId", "");
	if (region_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing regionId");
	}

	const std::optional<int64_t> note_opt = get_optional_std<int64_t> (root, "params.arguments.note");
	if (!note_opt || *note_opt < 0 || *note_opt > 127) {
		return jsonrpc_error (id, -32602, "Invalid note (expected 0..127)");
	}

	const std::optional<double> length_beats_opt = get_optional_std<double> (root, "params.arguments.lengthBeats");
	if (!length_beats_opt || !std::isfinite (*length_beats_opt) || *length_beats_opt <= 0.0) {
		return jsonrpc_error (id, -32602, "Invalid lengthBeats (expected > 0)");
	}

	const int64_t velocity_in = root.get<int64_t> ("params.arguments.velocity", 100);
	if (velocity_in < 0 || velocity_in > 127) {
		return jsonrpc_error (id, -32602, "Invalid velocity (expected 0..127)");
	}

	const int64_t channel_in = root.get<int64_t> ("params.arguments.channel", 1);
	if (channel_in < 1 || channel_in > 16) {
		return jsonrpc_error (id, -32602, "Invalid channel (expected 1..16)");
	}

	const std::optional<double>  region_beat_opt = get_optional_std<double> (root, "params.arguments.regionBeat");
	const std::optional<int64_t> sample_opt      = get_optional_std<int64_t> (root, "params.arguments.sample");

	samplepos_t bbt_sample      = 0;
	bool        have_bbt_target = false;
	std::string bbt_error;
	if (!parse_optional_bbt_target_sample (root, "params.arguments", bbt_sample, have_bbt_target, bbt_error)) {
		return jsonrpc_error (id, -32602, bbt_error);
	}

	if (region_beat_opt && (!std::isfinite (*region_beat_opt) || *region_beat_opt < 0.0)) {
		return jsonrpc_error (id, -32602, "Invalid regionBeat (expected >= 0)");
	}

	if (sample_opt && *sample_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid sample (expected >= 0)");
	}

	int position_arg_count = 0;
	if (region_beat_opt) {
		++position_arg_count;
	}
	if (sample_opt) {
		++position_arg_count;
	}
	if (have_bbt_target) {
		++position_arg_count;
	}
	if (position_arg_count != 1) {
		return jsonrpc_error (id, -32602, "Provide exactly one position: regionBeat, sample, or bar+beat");
	}

	const std::shared_ptr<ARDOUR::Region>     region      = region_by_mcp_id (region_id);
	const std::shared_ptr<ARDOUR::MidiRegion> midi_region = std::dynamic_pointer_cast<ARDOUR::MidiRegion> (region);
	if (!midi_region) {
		return jsonrpc_error (id, -32602, "regionId is not a MIDI region");
	}

	const std::shared_ptr<ARDOUR::MidiModel> model = midi_region->model ();
	if (!model) {
		return jsonrpc_error (id, -32000, "MIDI region model not available");
	}

	Temporal::Beats start_source_beats;
	std::string     position_origin;
	if (region_beat_opt) {
		start_source_beats = midi_region->region_beats_to_source_beats (Temporal::Beats::from_double (*region_beat_opt));
		position_origin    = "regionBeat";
	} else {
		samplepos_t target_sample = 0;
		if (sample_opt) {
			target_sample   = (samplepos_t)*sample_opt;
			position_origin = "sample";
		} else {
			target_sample   = bbt_sample;
			position_origin = "bbt";
		}
		start_source_beats = midi_region->absolute_time_to_source_beats (Temporal::timepos_t (target_sample));
	}

	if (start_source_beats < Temporal::Beats ()) {
		return jsonrpc_error (id, -32602, "Target position is before source start");
	}

	const Temporal::Beats length_beats = Temporal::Beats::from_double (*length_beats_opt);
	if (length_beats < Temporal::Beats::one_tick ()) {
		return jsonrpc_error (id, -32602, "lengthBeats too small (minimum is one tick)");
	}

	std::shared_ptr<Evoral::Note<Temporal::Beats>> note (
	    new Evoral::Note<Temporal::Beats> (
	        (uint8_t)(channel_in - 1),
	        start_source_beats,
	        length_beats,
	        (uint8_t)*note_opt,
	        (uint8_t)velocity_in));

	ARDOUR::MidiModel::NoteDiffCommand* cmd = model->new_note_diff_command ("add midi note");
	cmd->add (note);
	model->apply_diff_command_as_commit (_session, cmd);

	const std::shared_ptr<Evoral::Note<Temporal::Beats>> inserted = model->find_note (note->id ());
	if (!inserted) {
		return jsonrpc_error (id, -32000, "MIDI note insertion was rejected by overlap policy");
	}

	std::ostringstream structured;
	structured << "{\"added\":" << midi_note_json (region, inserted, position_origin)
	           << ",\"requested\":{"
	           << "\"note\":" << *note_opt
	           << ",\"velocity\":" << velocity_in
	           << ",\"channel\":" << channel_in
	           << ",\"lengthBeats\":" << *length_beats_opt;
	if (region_beat_opt) {
		structured << ",\"regionBeat\":" << *region_beat_opt
		           << ",\"sample\":null"
		           << ",\"bar\":null"
		           << ",\"beat\":null";
	} else if (sample_opt) {
		structured << ",\"regionBeat\":null"
		           << ",\"sample\":" << *sample_opt
		           << ",\"bar\":null"
		           << ",\"beat\":null";
	} else {
		const int    req_bar  = root.get<int> ("params.arguments.bar", 0);
		const double req_beat = root.get<double> ("params.arguments.beat", 0.0);
		structured << ",\"regionBeat\":null"
		           << ",\"sample\":null"
		           << ",\"bar\":" << req_bar
		           << ",\"beat\":" << req_beat;
	}
	structured << "}}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"MIDI note added\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_midi_note_list_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	(void)session;

	const std::string region_id = root.get<std::string> ("params.arguments.regionId", "");
	if (region_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing regionId");
	}

	const std::shared_ptr<ARDOUR::Region> region = region_by_mcp_id (region_id);
	if (!region) {
		return jsonrpc_error (id, -32602, "regionId not found");
	}
	const std::shared_ptr<ARDOUR::MidiRegion> midi_region = std::dynamic_pointer_cast<ARDOUR::MidiRegion> (region);
	if (!midi_region) {
		return jsonrpc_error (id, -32602, "regionId is not a MIDI region");
	}

	const std::shared_ptr<ARDOUR::MidiModel> model = midi_region->model ();
	if (!model) {
		return jsonrpc_error (id, -32000, "MIDI region model not available");
	}

	std::vector<std::string>        notes_json;
	const ARDOUR::MidiModel::Notes& notes = model->notes ();
	for (ARDOUR::MidiModel::Notes::const_iterator it = notes.begin (); it != notes.end (); ++it) {
		const std::shared_ptr<Evoral::Note<Temporal::Beats>>& note = *it;
		if (!note) {
			continue;
		}
		notes_json.push_back (midi_note_json (region, note, "list"));
	}

	std::ostringstream structured;
	structured << "{\"region\":" << midi_region_brief_json (region)
	           << ",\"count\":" << notes_json.size ()
	           << ",\"notes\":[";
	for (size_t i = 0; i < notes_json.size (); ++i) {
		if (i > 0) {
			structured << ",";
		}
		structured << notes_json[i];
	}
	structured << "]}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"MIDI notes listed\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_midi_note_edit_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session = session;

	std::string region_id = root.get<std::string> ("params.arguments.regionId", "");
	if (region_id.empty ()) {
		region_id = root.get<std::string> ("params.arguments.region_id", "");
	}
	if (region_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing regionId");
	}

	const std::shared_ptr<ARDOUR::Region> region = region_by_mcp_id (region_id);
	if (!region) {
		return jsonrpc_error (id, -32602, "regionId not found");
	}
	const std::shared_ptr<ARDOUR::MidiRegion> midi_region = std::dynamic_pointer_cast<ARDOUR::MidiRegion> (region);
	if (!midi_region) {
		return jsonrpc_error (id, -32602, "regionId is not a MIDI region");
	}

	const std::shared_ptr<ARDOUR::MidiModel> model = midi_region->model ();
	if (!model) {
		return jsonrpc_error (id, -32000, "MIDI region model not available");
	}

	boost::optional<pt::ptree&> edits_opt = root.get_child_optional ("params.arguments.edits");
	boost::optional<pt::ptree&> add_opt   = root.get_child_optional ("params.arguments.add");
	const bool                  has_edits = edits_opt && !edits_opt->empty ();
	const bool                  has_adds  = add_opt && !add_opt->empty ();
	if (!has_edits && !has_adds) {
		return jsonrpc_error (id, -32602, "Provide at least one item in edits or add");
	}

	struct PlannedNoteEdit {
		Evoral::event_id_t                             note_id;
		std::shared_ptr<Evoral::Note<Temporal::Beats>> note;
		bool                                           remove;
		bool                                           change_note;
		bool                                           change_velocity;
		bool                                           change_channel;
		bool                                           change_start;
		bool                                           change_length;
		uint8_t                                        note_value;
		uint8_t                                        velocity_value;
		uint8_t                                        channel_value;
		Temporal::Beats                                start_value;
		Temporal::Beats                                length_value;
	};

	std::vector<PlannedNoteEdit>    planned;
	std::vector<Evoral::event_id_t> not_found_ids;
	std::vector<std::string>        warnings;

	size_t requested_count = 0;
	size_t unchanged_count = 0;
	size_t invalid_count   = 0;

	if (has_edits)
	for (pt::ptree::const_iterator it = edits_opt->begin (); it != edits_opt->end (); ++it) {
		++requested_count;
		const pt::ptree& edit       = it->second;
		const size_t     edit_index = requested_count;

		std::optional<int64_t> note_id_opt = get_optional_std<int64_t> (edit, "noteId");
		if (!note_id_opt) {
			note_id_opt = get_optional_std<int64_t> (edit, "note_id");
		}
		if (!note_id_opt) {
			return jsonrpc_error (id, -32602, "Each edit item must include noteId");
		}
		if (*note_id_opt < INT32_MIN || *note_id_opt > INT32_MAX) {
			std::ostringstream w;
			w << "Edit " << edit_index << " skipped: noteId out of range";
			warnings.push_back (w.str ());
			++invalid_count;
			continue;
		}

		const Evoral::event_id_t                             note_id = (Evoral::event_id_t)*note_id_opt;
		const std::shared_ptr<Evoral::Note<Temporal::Beats>> note    = model->find_note (note_id);
		if (!note) {
			not_found_ids.push_back (note_id);
			continue;
		}

		const bool remove_note = edit.get<bool> ("delete", false);

		const std::optional<int64_t> note_value_opt      = get_optional_std<int64_t> (edit, "note");
		const std::optional<int64_t> delta_semitones_opt = get_optional_std<int64_t> (edit, "deltaSemitones");
		if (note_value_opt && delta_semitones_opt) {
			return jsonrpc_error (id, -32602, "Each edit item may include only one of: note or deltaSemitones");
		}

		const std::optional<int64_t> velocity_value_opt = get_optional_std<int64_t> (edit, "velocity");
		const std::optional<int64_t> delta_velocity_opt = get_optional_std<int64_t> (edit, "deltaVelocity");
		if (velocity_value_opt && delta_velocity_opt) {
			return jsonrpc_error (id, -32602, "Each edit item may include only one of: velocity or deltaVelocity");
		}

		const std::optional<double> start_beats_opt = get_optional_std<double> (edit, "startBeats");
		const std::optional<double> delta_beats_opt = get_optional_std<double> (edit, "deltaBeats");
		if (start_beats_opt && delta_beats_opt) {
			return jsonrpc_error (id, -32602, "Each edit item may include only one of: startBeats or deltaBeats");
		}

		const std::optional<int64_t> channel_opt      = get_optional_std<int64_t> (edit, "channel");
		const std::optional<double>  length_beats_opt = get_optional_std<double> (edit, "lengthBeats");

		if (start_beats_opt && (!std::isfinite (*start_beats_opt) || *start_beats_opt < 0.0)) {
			return jsonrpc_error (id, -32602, "Invalid startBeats (expected finite >= 0)");
		}
		if (delta_beats_opt && !std::isfinite (*delta_beats_opt)) {
			return jsonrpc_error (id, -32602, "Invalid deltaBeats (expected finite number)");
		}
		if (length_beats_opt && (!std::isfinite (*length_beats_opt) || *length_beats_opt <= 0.0)) {
			return jsonrpc_error (id, -32602, "Invalid lengthBeats (expected > 0)");
		}

		PlannedNoteEdit planned_edit;
		planned_edit.note_id         = note_id;
		planned_edit.note            = note;
		planned_edit.remove          = remove_note;
		planned_edit.change_note     = false;
		planned_edit.change_velocity = false;
		planned_edit.change_channel  = false;
		planned_edit.change_start    = false;
		planned_edit.change_length   = false;
		planned_edit.note_value      = note->note ();
		planned_edit.velocity_value  = note->velocity ();
		planned_edit.channel_value   = note->channel ();
		planned_edit.start_value     = note->time ();
		planned_edit.length_value    = note->length ();

		if (remove_note) {
			planned.push_back (planned_edit);
			continue;
		}

		bool        invalid_edit = false;
		std::string invalid_reason;

		int note_number = (int)note->note ();
		if (note_value_opt) {
			note_number = (int)*note_value_opt;
		} else if (delta_semitones_opt) {
			note_number += (int)*delta_semitones_opt;
		}
		if (note_number < 0 || note_number > 127) {
			invalid_edit   = true;
			invalid_reason = "note out of range after edit";
		}

		int velocity = (int)note->velocity ();
		if (!invalid_edit) {
			if (velocity_value_opt) {
				velocity = (int)*velocity_value_opt;
			} else if (delta_velocity_opt) {
				velocity += (int)*delta_velocity_opt;
			}
			if (velocity < 0 || velocity > 127) {
				invalid_edit   = true;
				invalid_reason = "velocity out of range after edit";
			}
		}

		int channel = (int)note->channel ();
		if (!invalid_edit && channel_opt) {
			channel = (int)*channel_opt - 1;
			if (channel < 0 || channel > 15) {
				invalid_edit   = true;
				invalid_reason = "channel out of range (expected 1..16)";
			}
		}

		Temporal::Beats start_source = note->time ();
		if (!invalid_edit && (start_beats_opt || delta_beats_opt)) {
			const Temporal::Beats current_region_beats = midi_region->source_beats_to_region_time (note->time ()).beats ();
			double                target_region_beats  = beats_to_double (current_region_beats);
			if (start_beats_opt) {
				target_region_beats = *start_beats_opt;
			} else {
				target_region_beats += *delta_beats_opt;
			}

			if (!std::isfinite (target_region_beats) || target_region_beats < 0.0) {
				invalid_edit   = true;
				invalid_reason = "start position out of range after edit";
			} else {
				start_source = midi_region->region_beats_to_source_beats (Temporal::Beats::from_double (target_region_beats));
				if (start_source < Temporal::Beats ()) {
					invalid_edit   = true;
					invalid_reason = "start position maps before source start";
				}
			}
		}

		Temporal::Beats length_source = note->length ();
		if (!invalid_edit && length_beats_opt) {
			length_source = Temporal::Beats::from_double (*length_beats_opt);
			if (length_source < Temporal::Beats::one_tick ()) {
				invalid_edit   = true;
				invalid_reason = "lengthBeats too small (minimum is one tick)";
			}
		}

		if (invalid_edit) {
			std::ostringstream w;
			w << "Edit " << edit_index << " for noteId " << note_id << " skipped: " << invalid_reason;
			warnings.push_back (w.str ());
			++invalid_count;
			continue;
		}

		planned_edit.note_value     = (uint8_t)note_number;
		planned_edit.velocity_value = (uint8_t)velocity;
		planned_edit.channel_value  = (uint8_t)channel;
		planned_edit.start_value    = start_source;
		planned_edit.length_value   = length_source;

		planned_edit.change_note     = (planned_edit.note_value != note->note ());
		planned_edit.change_velocity = (planned_edit.velocity_value != note->velocity ());
		planned_edit.change_channel  = (planned_edit.channel_value != note->channel ());
		planned_edit.change_start    = (planned_edit.start_value != note->time ());
		planned_edit.change_length   = (planned_edit.length_value != note->length ());

		if (!planned_edit.change_note && !planned_edit.change_velocity && !planned_edit.change_channel && !planned_edit.change_start && !planned_edit.change_length) {
			++unchanged_count;
			continue;
		}

		planned.push_back (planned_edit);
	}

	std::vector<std::shared_ptr<Evoral::Note<Temporal::Beats>>> planned_adds;
	if (has_adds) {
		for (pt::ptree::const_iterator it = add_opt->begin (); it != add_opt->end (); ++it) {
			const pt::ptree& item = it->second;

			const std::optional<int64_t> note_opt = get_optional_std<int64_t> (item, "note");
			if (!note_opt || *note_opt < 0 || *note_opt > 127) {
				return jsonrpc_error (id, -32602, "Each add item must include note (0..127)");
			}

			int64_t velocity_in = 100;
			const std::optional<int64_t> vel_opt = get_optional_std<int64_t> (item, "velocity");
			if (vel_opt) {
				velocity_in = *vel_opt;
			}
			if (velocity_in < 0 || velocity_in > 127) {
				return jsonrpc_error (id, -32602, "Invalid add velocity (expected 0..127)");
			}

			int64_t channel_in = 1;
			const std::optional<int64_t> ch_opt = get_optional_std<int64_t> (item, "channel");
			if (ch_opt) {
				channel_in = *ch_opt;
			}
			if (channel_in < 1 || channel_in > 16) {
				return jsonrpc_error (id, -32602, "Invalid add channel (expected 1..16)");
			}

			std::optional<double> start_opt = get_optional_std<double> (item, "startBeats");
			if (!start_opt) {
				start_opt = get_optional_std<double> (item, "start_beats");
			}
			if (!start_opt || !std::isfinite (*start_opt) || *start_opt < 0.0) {
				return jsonrpc_error (id, -32602, "Each add item must include finite startBeats >= 0");
			}

			std::optional<double> len_opt = get_optional_std<double> (item, "lengthBeats");
			if (!len_opt) {
				len_opt = get_optional_std<double> (item, "length_beats");
			}
			if (!len_opt || !std::isfinite (*len_opt) || *len_opt <= 0.0) {
				return jsonrpc_error (id, -32602, "Each add item must include finite lengthBeats > 0");
			}

			const Temporal::Beats start_source = midi_region->region_beats_to_source_beats (Temporal::Beats::from_double (*start_opt));
			if (start_source < Temporal::Beats ()) {
				return jsonrpc_error (id, -32602, "Add startBeats maps before source start");
			}
			const Temporal::Beats length_source = Temporal::Beats::from_double (*len_opt);
			if (length_source < Temporal::Beats::one_tick ()) {
				return jsonrpc_error (id, -32602, "Add lengthBeats too small (minimum is one tick)");
			}

			std::shared_ptr<Evoral::Note<Temporal::Beats>> new_note (
			    new Evoral::Note<Temporal::Beats> (
			        (uint8_t)(channel_in - 1),
			        start_source,
			        length_source,
			        (uint8_t)*note_opt,
			        (uint8_t)velocity_in));
			planned_adds.push_back (new_note);
		}
	}

	const size_t queued_count = planned.size () + planned_adds.size ();
	if (queued_count > 0) {
		ARDOUR::MidiModel::NoteDiffCommand* cmd = model->new_note_diff_command ("edit midi notes");
		for (size_t i = 0; i < planned.size (); ++i) {
			const PlannedNoteEdit& e = planned[i];
			if (e.remove) {
				cmd->remove (e.note);
				continue;
			}
			if (e.change_note) {
				cmd->change (e.note, ARDOUR::MidiModel::NoteDiffCommand::NoteNumber, e.note_value);
			}
			if (e.change_velocity) {
				cmd->change (e.note, ARDOUR::MidiModel::NoteDiffCommand::Velocity, e.velocity_value);
			}
			if (e.change_channel) {
				cmd->change (e.note, ARDOUR::MidiModel::NoteDiffCommand::Channel, e.channel_value);
			}
			if (e.change_start) {
				cmd->change (e.note, ARDOUR::MidiModel::NoteDiffCommand::StartTime, e.start_value);
			}
			if (e.change_length) {
				cmd->change (e.note, ARDOUR::MidiModel::NoteDiffCommand::Length, e.length_value);
			}
		}
		for (size_t i = 0; i < planned_adds.size (); ++i) {
			cmd->add (planned_adds[i]);
		}
		model->apply_diff_command_as_commit (_session, cmd);
	}

	size_t                          changed_count  = 0;
	size_t                          deleted_count  = 0;
	size_t                          rejected_count = 0;
	std::vector<std::string>        changed_notes_json;
	std::vector<Evoral::event_id_t> deleted_ids;

	for (size_t i = 0; i < planned.size (); ++i) {
		const PlannedNoteEdit&                               e     = planned[i];
		const std::shared_ptr<Evoral::Note<Temporal::Beats>> after = model->find_note (e.note_id);

		if (e.remove) {
			if (after) {
				++rejected_count;
				std::ostringstream w;
				w << "Delete for noteId " << e.note_id << " was rejected";
				warnings.push_back (w.str ());
			} else {
				++deleted_count;
				deleted_ids.push_back (e.note_id);
			}
			continue;
		}

		if (!after) {
			++rejected_count;
			std::ostringstream w;
			w << "Edit for noteId " << e.note_id << " was rejected (note no longer present)";
			warnings.push_back (w.str ());
			continue;
		}

		bool mismatch = false;
		if (e.change_note && after->note () != e.note_value) {
			mismatch = true;
		}
		if (e.change_velocity && after->velocity () != e.velocity_value) {
			mismatch = true;
		}
		if (e.change_channel && after->channel () != e.channel_value) {
			mismatch = true;
		}
		if (e.change_start && after->time () != e.start_value) {
			mismatch = true;
		}
		if (e.change_length && after->length () != e.length_value) {
			mismatch = true;
		}

		if (mismatch) {
			++rejected_count;
			std::ostringstream w;
			w << "Edit for noteId " << e.note_id << " did not fully apply";
			warnings.push_back (w.str ());
			continue;
		}

		++changed_count;
		changed_notes_json.push_back (midi_note_json (region, after, "edit"));
	}

	std::vector<Evoral::event_id_t> added_ids;
	std::vector<std::string>        added_notes_json;
	for (size_t i = 0; i < planned_adds.size (); ++i) {
		const std::shared_ptr<Evoral::Note<Temporal::Beats>> inserted = model->find_note (planned_adds[i]->id ());
		if (!inserted) {
			++rejected_count;
			warnings.push_back ("Added note was rejected by overlap policy");
			continue;
		}
		added_ids.push_back (inserted->id ());
		added_notes_json.push_back (midi_note_json (region, inserted, "add"));
	}

	std::ostringstream structured;
	structured << "{\"region\":" << midi_region_brief_json (region)
	           << ",\"summary\":{"
	           << "\"requested\":" << requested_count
	           << ",\"queued\":" << queued_count
	           << ",\"changed\":" << changed_count
	           << ",\"deleted\":" << deleted_count
	           << ",\"added\":" << added_ids.size ()
	           << ",\"unchanged\":" << unchanged_count
	           << ",\"notFound\":" << not_found_ids.size ()
	           << ",\"invalid\":" << invalid_count
	           << ",\"rejected\":" << rejected_count
	           << "}"
	           << ",\"changed\":[";
	for (size_t i = 0; i < changed_notes_json.size (); ++i) {
		if (i > 0) {
			structured << ",";
		}
		structured << changed_notes_json[i];
	}
	structured << "],\"added\":[";
	for (size_t i = 0; i < added_notes_json.size (); ++i) {
		if (i > 0) {
			structured << ",";
		}
		structured << added_notes_json[i];
	}
	structured << "],\"addedNoteIds\":[";
	for (size_t i = 0; i < added_ids.size (); ++i) {
		if (i > 0) {
			structured << ",";
		}
		structured << added_ids[i];
	}
	structured << "],\"addedIds\":[";
	for (size_t i = 0; i < added_ids.size (); ++i) {
		if (i > 0) {
			structured << ",";
		}
		structured << added_ids[i];
	}
	structured << "],\"deletedNoteIds\":[";
	for (size_t i = 0; i < deleted_ids.size (); ++i) {
		if (i > 0) {
			structured << ",";
		}
		structured << deleted_ids[i];
	}
	structured << "],\"notFoundNoteIds\":[";
	for (size_t i = 0; i < not_found_ids.size (); ++i) {
		if (i > 0) {
			structured << ",";
		}
		structured << not_found_ids[i];
	}
	structured << "],\"warnings\":" << json_string_array (warnings) << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"MIDI notes edited\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_midi_note_import_json_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session = session;

	boost::optional<pt::ptree&> midi_opt = root.get_child_optional ("params.arguments.midi");
	if (!midi_opt) {
		return jsonrpc_error (id, -32602, "Missing midi object");
	}

	const std::string region_id      = root.get<std::string> ("params.arguments.regionId", "");
	const std::string track_id_arg   = root.get<std::string> ("params.arguments.trackId", "");
	const std::string requested_name = root.get<std::string> ("params.arguments.name", "");

	bool                            created_region = false;
	std::shared_ptr<ARDOUR::Track>  target_track;
	std::shared_ptr<ARDOUR::Region> target_region;

	if (!region_id.empty ()) {
		target_region = region_by_mcp_id (region_id);
		if (!target_region) {
			return jsonrpc_error (id, -32602, "regionId not found");
		}

		if (!track_id_arg.empty ()) {
			std::shared_ptr<ARDOUR::Route> r = route_by_mcp_id (_session, track_id_arg);
			target_track                     = std::dynamic_pointer_cast<ARDOUR::Track> (r);
		}
	} else {
		if (track_id_arg.empty ()) {
			return jsonrpc_error (id, -32602, "Provide regionId, or trackId with range endpoints");
		}

		std::shared_ptr<ARDOUR::Route> route                = route_by_mcp_id (_session, track_id_arg);
		target_track                                        = std::dynamic_pointer_cast<ARDOUR::Track> (route);
		const std::shared_ptr<ARDOUR::MidiTrack> midi_track = std::dynamic_pointer_cast<ARDOUR::MidiTrack> (target_track);
		if (!midi_track) {
			return jsonrpc_error (id, -32602, "trackId is not a MIDI track");
		}

		samplepos_t start_sample = 0;
		samplepos_t end_sample   = 0;
		std::string range_error;
		if (!parse_range_endpoints (root, "params.arguments", start_sample, end_sample, range_error)) {
			return jsonrpc_error (id, -32602, range_error);
		}
		if (end_sample <= start_sample) {
			return jsonrpc_error (id, -32602, "Invalid range: end must be greater than start");
		}

		std::string create_error;
		if (!create_midi_region_on_track (_session, target_track, start_sample, end_sample, requested_name, target_region, create_error)) {
			return jsonrpc_error (id, -32000, create_error);
		}
		created_region = true;
	}

	const std::shared_ptr<ARDOUR::MidiRegion> midi_region = std::dynamic_pointer_cast<ARDOUR::MidiRegion> (target_region);
	if (!midi_region) {
		return jsonrpc_error (id, -32602, "Target region is not a MIDI region");
	}

	const std::shared_ptr<ARDOUR::MidiModel> model = midi_region->model ();
	if (!model) {
		return jsonrpc_error (id, -32000, "MIDI region model not available");
	}

	std::vector<MidiJsonEventDef> expanded_events;
	std::vector<MidiJsonNoteDef>  note_defs;
	std::vector<std::string>      warnings;
	int                           channel                 = 9;
	bool                          one_based_channel_input = true;
	bool                          is_drum_mode            = false;
	int                           ticks_per_quarter       = 480;
	int                           time_sig_num            = 4;
	int                           time_sig_den            = 4;
	std::string                   parse_error;

	if (!parse_midi_json_events (*midi_opt, expanded_events, channel, one_based_channel_input, is_drum_mode, ticks_per_quarter, time_sig_num, time_sig_den, warnings, parse_error)) {
		return jsonrpc_error (id, -32602, parse_error);
	}
	if (!build_midi_json_note_defs (expanded_events, ticks_per_quarter, time_sig_num, time_sig_den, note_defs, warnings, parse_error)) {
		return jsonrpc_error (id, -32602, parse_error);
	}

	ARDOUR::MidiModel::NoteDiffCommand*                         cmd = model->new_note_diff_command ("import midi json");
	std::vector<std::shared_ptr<Evoral::Note<Temporal::Beats>>> requested_notes;
	requested_notes.reserve (note_defs.size ());

	bool uses_per_event_channels = false;
	for (size_t i = 0; i < expanded_events.size (); ++i) {
		if (expanded_events[i].channel != channel) {
			uses_per_event_channels = true;
			break;
		}
	}

	for (size_t i = 0; i < note_defs.size (); ++i) {
		if (note_defs[i].note < 0 || note_defs[i].note > 127 || note_defs[i].velocity < 0 || note_defs[i].velocity > 127 || note_defs[i].channel < 0 || note_defs[i].channel > 15) {
			std::ostringstream w;
			w << "Skipped invalid note/velocity/channel values at index " << i;
			warnings.push_back (w.str ());
			continue;
		}

		const Temporal::Beats start_source_beats = midi_region->region_beats_to_source_beats (Temporal::Beats::from_double (note_defs[i].start_quarters));
		if (start_source_beats < Temporal::Beats ()) {
			std::ostringstream w;
			w << "Skipped note before source start at index " << i;
			warnings.push_back (w.str ());
			continue;
		}

		const Temporal::Beats length_beats = Temporal::Beats::from_double (note_defs[i].length_quarters);
		if (length_beats < Temporal::Beats ()) {
			std::ostringstream w;
			w << "Skipped note with negative length at index " << i;
			warnings.push_back (w.str ());
			continue;
		}
		if (!is_drum_mode && length_beats < Temporal::Beats::one_tick ()) {
			std::ostringstream w;
			w << "Skipped note shorter than one tick at index " << i;
			warnings.push_back (w.str ());
			continue;
		}

		std::shared_ptr<Evoral::Note<Temporal::Beats>> note (
		    new Evoral::Note<Temporal::Beats> (
		        (uint8_t)note_defs[i].channel,
		        start_source_beats,
		        length_beats,
		        (uint8_t)note_defs[i].note,
		        (uint8_t)note_defs[i].velocity));
		cmd->add (note);
		requested_notes.push_back (note);
	}

	if (!requested_notes.empty ()) {
		model->apply_diff_command_as_commit (_session, cmd);
	} else {
		delete cmd;
	}

	size_t inserted_count = 0;
	for (size_t i = 0; i < requested_notes.size (); ++i) {
		if (model->find_note (requested_notes[i]->id ())) {
			++inserted_count;
		}
	}

	const size_t rejected_count = (note_defs.size () >= inserted_count) ? (note_defs.size () - inserted_count) : 0;

	std::ostringstream structured;
	structured << "{\"createdRegion\":" << (created_region ? "true" : "false")
	           << ",\"region\":" << midi_region_brief_json (target_region)
	           << ",\"summary\":{"
	           << "\"channelBase\":\"" << (one_based_channel_input ? "one" : "zero") << "\""
	           << ","
	           << "\"channel\":" << (channel + 1)
	           << ",\"defaultChannel\":" << (channel + 1)
	           << ",\"usesPerEventChannels\":" << (uses_per_event_channels ? "true" : "false")
	           << ",\"isDrumMode\":" << (is_drum_mode ? "true" : "false")
	           << ",\"ticksPerQuarter\":" << ticks_per_quarter
	           << ",\"timeSignature\":{\"numerator\":" << time_sig_num << ",\"denominator\":" << time_sig_den << "}"
	           << ",\"eventsExpanded\":" << expanded_events.size ()
	           << ",\"notesRequested\":" << note_defs.size ()
	           << ",\"notesAttempted\":" << requested_notes.size ()
	           << ",\"notesInserted\":" << inserted_count
	           << ",\"notesRejected\":" << rejected_count
	           << "}"
	           << ",\"warnings\":" << json_string_array (warnings);
	if (target_track) {
		structured << ",\"trackId\":\"" << json_escape (target_track->id ().to_s ()) << "\""
		           << ",\"trackName\":\"" << json_escape (target_track->name ()) << "\"";
	} else {
		structured << ",\"trackId\":null"
		           << ",\"trackName\":null";
	}
	if (requested_name.empty ()) {
		structured << ",\"requestedName\":null";
	} else {
		structured << ",\"requestedName\":\"" << json_escape (requested_name) << "\"";
	}
	structured << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"MIDI JSON imported\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_midi_note_get_json_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	(void)session;

	const std::string region_id = root.get<std::string> ("params.arguments.regionId", "");
	if (region_id.empty ()) {
		return jsonrpc_error (id, -32602, "Missing regionId");
	}

	const int64_t ticks_per_quarter_in = root.get<int64_t> ("params.arguments.ticksPerQuarter", 480);
	if (ticks_per_quarter_in <= 0 || ticks_per_quarter_in > 96000) {
		return jsonrpc_error (id, -32602, "Invalid ticksPerQuarter (expected 1..96000)");
	}
	const int ticks_per_quarter = (int)ticks_per_quarter_in;

	const std::string time_signature = root.get<std::string> ("params.arguments.timeSignature", "4/4");
	int               time_sig_num   = 4;
	int               time_sig_den   = 4;
	if (!parse_time_signature (time_signature, time_sig_num, time_sig_den)) {
		return jsonrpc_error (id, -32602, "Invalid timeSignature (expected format N/D)");
	}

	const std::shared_ptr<ARDOUR::Region> region = region_by_mcp_id (region_id);
	if (!region) {
		return jsonrpc_error (id, -32602, "regionId not found");
	}
	const std::shared_ptr<ARDOUR::MidiRegion> midi_region = std::dynamic_pointer_cast<ARDOUR::MidiRegion> (region);
	if (!midi_region) {
		return jsonrpc_error (id, -32602, "regionId is not a MIDI region");
	}

	const std::shared_ptr<ARDOUR::MidiModel> model = midi_region->model ();
	if (!model) {
		return jsonrpc_error (id, -32000, "MIDI region model not available");
	}

	struct ExportEvent {
		double      quarters;
		double      length;
		size_t      ordinal;
		int         note;
		int         velocity;
		int         channel;
	};

	std::vector<ExportEvent> events;
	std::vector<std::string> warnings;
	std::map<int, size_t>    channel_counts;
	size_t                   notes_seen     = 0;
	size_t                   notes_exported = 0;

	const ARDOUR::MidiModel::Notes& notes = model->notes ();
	for (ARDOUR::MidiModel::Notes::const_iterator it = notes.begin (); it != notes.end (); ++it) {
		const std::shared_ptr<Evoral::Note<Temporal::Beats>>& note = *it;
		if (!note) {
			continue;
		}
		++notes_seen;

		const int note_num = (int)note->note ();
		const int velocity = (int)note->velocity ();
		const int channel  = (int)note->channel ();
		if (note_num < 0 || note_num > 127 || velocity < 0 || velocity > 127 || channel < 0 || channel > 15) {
			std::ostringstream w;
			w << "Skipped note with invalid note/velocity/channel (noteId " << note->id () << ")";
			warnings.push_back (w.str ());
			continue;
		}

		const Temporal::Beats start_source_beats = note->time ();
		const Temporal::Beats end_source_beats   = start_source_beats + note->length ();
		if (end_source_beats < start_source_beats) {
			std::ostringstream w;
			w << "Skipped note with negative length (noteId " << note->id () << ")";
			warnings.push_back (w.str ());
			continue;
		}

		const Temporal::Beats start_region_beats = midi_region->source_beats_to_region_time (start_source_beats).beats ();
		const Temporal::Beats end_region_beats   = midi_region->source_beats_to_region_time (end_source_beats).beats ();
		const double          start_quarters     = beats_to_double (start_region_beats);
		const double          end_quarters       = beats_to_double (end_region_beats);
		if (!std::isfinite (start_quarters) || !std::isfinite (end_quarters) || end_quarters < start_quarters) {
			std::ostringstream w;
			w << "Skipped note with invalid export timing (noteId " << note->id () << ")";
			warnings.push_back (w.str ());
			continue;
		}

		ExportEvent ev;
		ev.quarters = start_quarters;
		ev.length   = end_quarters - start_quarters;
		ev.ordinal  = events.size ();
		ev.note     = note_num;
		ev.velocity = velocity;
		ev.channel  = channel;
		events.push_back (ev);

		channel_counts[channel] += 1;
		++notes_exported;
	}

	std::sort (
	    events.begin (),
	    events.end (),
		    [] (const ExportEvent& a, const ExportEvent& b) {
			    if (a.quarters != b.quarters) {
				    return a.quarters < b.quarters;
			    }
			    if (a.channel != b.channel) {
				    return a.channel < b.channel;
			    }
		    if (a.note != b.note) {
			    return a.note < b.note;
		    }
		    return a.ordinal < b.ordinal;
	    });

	int    default_channel = 9;
	size_t best_count      = 0;
	for (std::map<int, size_t>::const_iterator it = channel_counts.begin (); it != channel_counts.end (); ++it) {
		if (it->second > best_count) {
			best_count      = it->second;
			default_channel = it->first;
		}
	}

	std::ostringstream events_json;
	events_json << "[";
	bool   first_event     = true;
	size_t events_exported = 0;
	for (size_t i = 0; i < events.size (); ++i) {
		int bar  = 0;
		int beat = 0;
		int tick = 0;
		if (!quarters_to_midi_json_time (events[i].quarters, time_sig_num, time_sig_den, ticks_per_quarter, bar, beat, tick)) {
			std::ostringstream w;
			w << "Skipped event with unrepresentable timing at event index " << i;
			warnings.push_back (w.str ());
			continue;
		}

		if (!first_event) {
			events_json << ",";
		}
		first_event = false;
			events_json << "{\"bar\":" << bar
			            << ",\"b\":" << beat
			            << ",\"t\":" << tick
			            << ",\"n\":" << events[i].note
			            << ",\"v\":" << events[i].velocity
			            << ",\"l\":" << events[i].length;
		if (events[i].channel != default_channel) {
			events_json << ",\"channel\":" << (events[i].channel + 1);
		}
		events_json << "}";
		++events_exported;
	}
	events_json << "]";

	std::ostringstream midi_json;
	midi_json << "{\"channel_base\":\"one\""
	          << ",\"channel\":" << (default_channel + 1)
	          << ",\"is_drum_mode\":false"
	          << ",\"time_signature\":\"" << json_escape (time_signature) << "\""
	          << ",\"ticks_per_quarter\":" << ticks_per_quarter
	          << ",\"midi_events\":" << events_json.str ()
	          << "}";

	std::ostringstream structured;
	structured << "{\"region\":" << midi_region_brief_json (region)
	           << ",\"midi\":" << midi_json.str ()
	           << ",\"summary\":{"
	           << "\"notesInRegion\":" << notes_seen
	           << ",\"notesExported\":" << notes_exported
	           << ",\"eventsExported\":" << events_exported
	           << ",\"defaultChannel\":" << (default_channel + 1)
	           << ",\"defaultChannelRaw\":" << default_channel
	           << "}"
	           << ",\"warnings\":" << json_string_array (warnings)
	           << "}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"MIDI JSON exported\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_region_get_info_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session = session;

	const bool include_analysis = root.get<bool> ("params.arguments.includeAnalysis", false);

	std::shared_ptr<ARDOUR::Region> region;
	std::string                     region_resolved_via;
	std::string                     region_error;
	if (!resolve_region_argument_or_selected_at_playhead (_session, root, "params.arguments", region, region_resolved_via, region_error)) {
		return jsonrpc_error (id, -32602, region_error);
	}

	std::optional<double> analyzed_maximum_amplitude;
	std::optional<double> analyzed_rms;
	if (include_analysis) {
		const std::shared_ptr<ARDOUR::AudioRegion> audio_region = std::dynamic_pointer_cast<ARDOUR::AudioRegion> (region);
		if (audio_region) {
			const double max_amp = audio_region->maximum_amplitude ();
			if (std::isfinite (max_amp) && max_amp >= 0.0) {
				analyzed_maximum_amplitude = max_amp;
			}

			const double rms = audio_region->rms ();
			if (std::isfinite (rms) && rms >= 0.0) {
				analyzed_rms = rms;
			}
		}
	}

	std::string structured = region_info_json (
	    region,
	    region_resolved_via,
	    include_analysis,
	    analyzed_maximum_amplitude,
	    analyzed_rms);

	/* Hypnomix: fades and region FX count, so a client can read back what region_set_fades / region_fx_* wrote */
	const std::string::size_type close = structured.rfind ('}');
	if (close != std::string::npos) {
		std::ostringstream fd;
		fd << ",\"fx_count\":" << region->n_region_fx ();
		if (const std::shared_ptr<ARDOUR::AudioRegion> ar = std::dynamic_pointer_cast<ARDOUR::AudioRegion> (region)) {
			fd << ",\"fadeInSamples\":" << ar->fade_in_length ().samples ()
			   << ",\"fadeOutSamples\":" << ar->fade_out_length ().samples ()
			   << ",\"fadeInActive\":" << (ar->fade_in_active () ? "true" : "false")
			   << ",\"fadeOutActive\":" << (ar->fade_out_active () ? "true" : "false")
			   << ",\"envelopeActive\":" << (ar->envelope_active () ? "true" : "false")
			   << hx_region_source_json (ar);
		}
		structured.insert (close, fd.str ());

	}

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Region info\"}],\"structuredContent\":") + structured + "}");
}

/* --------------------------------------------------------------------------
 * HypnoMix Sampler: plugin_set_property (LV2 patch:writable properties)
 * -------------------------------------------------------------------------- */

static std::string
hx_sampler_plugin_set_property (ARDOUR::Session& session, PBD::EventLoop* loop, const pt::ptree& root, const std::string& id)
{
	/* "id" like the other plugin_* tools; "trackId" kept as an alias */
	const std::string track_id     = hx_arg_string (root, { "id", "trackId" }).value_or ("");
	const int         plugin_index = root.get<int> ("params.arguments.pluginIndex", -1);
	const std::string prop_uri     = root.get<std::string> ("params.arguments.propertyUri", "");
	const std::string value_str    = root.get<std::string> ("params.arguments.value", "");
	const std::string value_type   = root.get<std::string> ("params.arguments.valueType", "path");

	if (track_id.empty () || plugin_index < 0 || prop_uri.empty ()) {
		return jsonrpc_error (id, -32602, "Missing id, pluginIndex, or propertyUri");
	}
	if (value_type != "path" && value_type != "string") {
		return jsonrpc_error (id, -32602, "valueType must be path or string");
	}
	if (value_str.empty ()) {
		return jsonrpc_error (id, -32602, "Missing value");
	}

	ARDOUR::Session* sess = &session;
	return hx_run_on_ui (loop, id, 10000, [sess, id, track_id, plugin_index, prop_uri, value_str, value_type] () -> std::string {
		std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (*sess, track_id);
		if (!route) {
			return jsonrpc_error (id, -32602, "Unknown trackId");
		}
		std::shared_ptr<ARDOUR::Processor> proc = route->nth_plugin ((uint32_t)plugin_index);
		std::shared_ptr<ARDOUR::PluginInsert> pi = std::dynamic_pointer_cast<ARDOUR::PluginInsert> (proc);
		if (!pi || !pi->plugin (0)) {
			return jsonrpc_error (id, -32602, "No plug-in at pluginIndex");
		}

		const uint32_t key = ARDOUR::URIMap::instance ().uri_to_id (prop_uri.c_str ());
		/* only properties the plug-in declares writable (patch:writable), so a typo is refused, not "set" */
		const ARDOUR::Plugin::PropertyDescriptors& props = pi->plugin (0)->get_supported_properties ();
		if (props.find (key) == props.end ()) {
			return jsonrpc_error (id, -32602, "The plug-in has no writable property " + prop_uri);
		}
		const ARDOUR::Variant::Type vtype = (value_type == "string") ? ARDOUR::Variant::STRING : ARDOUR::Variant::PATH;
		const ARDOUR::Variant val (vtype, value_str);

		const uint32_t count = pi->get_count ();
		for (uint32_t i = 0; i < count; ++i) {
			if (std::shared_ptr<ARDOUR::Plugin> p = pi->plugin (i)) {
				p->set_property (key, val);
			}
		}

		std::ostringstream st;
		st << "{\"trackId\":" << hxg_jstr (track_id)
		   << ",\"pluginIndex\":" << plugin_index
		   << ",\"propertyUri\":" << hxg_jstr (prop_uri)
		   << ",\"value\":" << hxg_jstr (value_str)
		   << ",\"valueType\":" << hxg_jstr (value_type) << "}";
		return hx_result (id, "Property set", st.str ());
	});
}

static bool
dispatch_hx_sampler_tool_call (ARDOUR::Session& session, PBD::EventLoop* loop, const std::string& tool_name, const pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "plugin/set_property") {
		response = hx_guarded (id, [&] () { return hx_sampler_plugin_set_property (session, loop, root, id); });
		return true;
	}
	return false;
}


static std::string
handle_region_set_gain_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session = session;

	const std::optional<double> linear          = get_optional_std<double> (root, "params.arguments.linear");
	const std::optional<double> db              = get_optional_std<double> (root, "params.arguments.db");
	const bool                  invert_polarity = root.get<bool> ("params.arguments.invertPolarity", false);

	if (!linear && !db) {
		return jsonrpc_error (id, -32602, "Provide one of: linear or db");
	}
	if (linear && db) {
		return jsonrpc_error (id, -32602, "Provide only one of: linear or db");
	}

	if (linear) {
		if (!std::isfinite (*linear) || *linear < 0.0) {
			return jsonrpc_error (id, -32602, "Invalid linear gain (expected finite >= 0)");
		}
	}
	if (db) {
		if (!std::isfinite (*db)) {
			return jsonrpc_error (id, -32602, "Invalid dB value");
		}
	}

	std::shared_ptr<ARDOUR::Region>      region;
	std::shared_ptr<ARDOUR::AudioRegion> audio_region;
	std::string                          region_resolved_via;
	std::string                          region_error;
	if (!resolve_audio_region_argument_or_selected_at_playhead (
	        _session,
	        root,
	        "params.arguments",
	        region,
	        audio_region,
	        region_resolved_via,
	        region_error)) {
		return jsonrpc_error (id, -32602, region_error);
	}

	const double previous_gain = audio_region->scale_amplitude ();
	const double previous_db   = safe_region_gain_db (previous_gain);
	double       new_magnitude = std::fabs (previous_gain);

	if (linear) {
		new_magnitude = *linear;
	} else {
		new_magnitude = (*db <= -192.0) ? 0.0 : dB_to_coefficient (*db);
	}

	if (!std::isfinite (new_magnitude) || new_magnitude < 0.0) {
		return jsonrpc_error (id, -32602, "Invalid mapped region gain");
	}

	double sign = (previous_gain < 0.0) ? -1.0 : 1.0;
	if (invert_polarity) {
		sign *= -1.0;
	}
	const double new_gain = (new_magnitude == 0.0) ? 0.0 : (new_magnitude * sign);
	const bool   updated  = (new_gain != previous_gain);

	if (updated) {
		_session.begin_reversible_command ("set region gain");
		region->clear_changes ();
		audio_region->set_scale_amplitude ((ARDOUR::gain_t)new_gain);
		_session.add_command (new PBD::StatefulDiffCommand (region));
		_session.commit_reversible_command ();
	}

	std::ostringstream structured;
	structured << "{\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
	           << ",\"name\":\"" << json_escape (region->name ()) << "\""
	           << ",\"resolvedVia\":\"" << json_escape (region_resolved_via) << "\""
	           << ",\"updated\":" << (updated ? "true" : "false")
	           << ",\"requested\":{"
	           << "\"linear\":";
	if (linear) {
		structured << *linear;
	} else {
		structured << "null";
	}
	structured << ",\"db\":";
	if (db) {
		structured << *db;
	} else {
		structured << "null";
	}
	structured << ",\"invertPolarity\":" << (invert_polarity ? "true" : "false")
	           << "},\"gain\":{"
	           << "\"previousLinear\":" << previous_gain
	           << ",\"previousDb\":" << previous_db
	           << ",\"linear\":" << audio_region->scale_amplitude ()
	           << ",\"db\":" << safe_region_gain_db (audio_region->scale_amplitude ())
	           << ",\"polarityInverted\":" << (audio_region->scale_amplitude () < 0.0 ? "true" : "false")
	           << "}}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + (updated ? "Region gain updated" : "Region gain unchanged") + "\"}],\"structuredContent\":" + structured.str () + "}");
}

static std::string
handle_region_normalize_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session = session;

	const double target_db = root.get<double> ("params.arguments.targetDb", 0.0);
	if (!std::isfinite (target_db)) {
		return jsonrpc_error (id, -32602, "Invalid targetDb");
	}

	std::shared_ptr<ARDOUR::Region>      region;
	std::shared_ptr<ARDOUR::AudioRegion> audio_region;
	std::string                          region_resolved_via;
	std::string                          region_error;
	if (!resolve_audio_region_argument_or_selected_at_playhead (
	        _session,
	        root,
	        "params.arguments",
	        region,
	        audio_region,
	        region_resolved_via,
	        region_error)) {
		return jsonrpc_error (id, -32602, region_error);
	}

	const double peak_amplitude = audio_region->maximum_amplitude ();
	if (!std::isfinite (peak_amplitude) || peak_amplitude < 0.0) {
		return jsonrpc_error (id, -32000, "Failed to analyze region peak amplitude");
	}

	const double previous_gain = audio_region->scale_amplitude ();
	const double previous_db   = safe_region_gain_db (previous_gain);

	_session.begin_reversible_command ("normalize region");
	region->clear_changes ();
	audio_region->normalize ((float)peak_amplitude, (float)target_db);
	const double normalized_gain = audio_region->scale_amplitude ();
	const bool   updated         = (normalized_gain != previous_gain);
	_session.add_command (new PBD::StatefulDiffCommand (region));
	_session.commit_reversible_command ();

	std::ostringstream structured;
	structured << "{\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
	           << ",\"name\":\"" << json_escape (region->name ()) << "\""
	           << ",\"resolvedVia\":\"" << json_escape (region_resolved_via) << "\""
	           << ",\"targetDb\":" << target_db
	           << ",\"peakAmplitude\":" << peak_amplitude
	           << ",\"updated\":" << (updated ? "true" : "false")
	           << ",\"gain\":{"
	           << "\"previousLinear\":" << previous_gain
	           << ",\"previousDb\":" << previous_db
	           << ",\"linear\":" << audio_region->scale_amplitude ()
	           << ",\"db\":" << safe_region_gain_db (audio_region->scale_amplitude ())
	           << ",\"polarityInverted\":" << (audio_region->scale_amplitude () < 0.0 ? "true" : "false")
	           << "}}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + (updated ? "Region normalized" : "Region unchanged") + "\"}],\"structuredContent\":" + structured.str () + "}");
}

static std::string
handle_region_split_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session = session;

	Temporal::TempoMap::fetch ();

	const std::optional<int64_t> sample_opt = get_optional_std<int64_t> (root, "params.arguments.sample");
	if (sample_opt && *sample_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid sample (expected >= 0)");
	}

	samplepos_t bbt_sample      = 0;
	bool        have_bbt_target = false;
	std::string bbt_error;
	if (!parse_optional_bbt_target_sample (root, "params.arguments", bbt_sample, have_bbt_target, bbt_error)) {
		return jsonrpc_error (id, -32602, bbt_error);
	}

	if (sample_opt && have_bbt_target) {
		return jsonrpc_error (id, -32602, "Provide either sample or bar+beat, not both");
	}

	std::shared_ptr<ARDOUR::Region> region;
	std::string                     region_resolved_via;
	std::string                     region_error;
	if (!resolve_region_argument_or_selected_at_playhead (_session, root, "params.arguments", region, region_resolved_via, region_error)) {
		return jsonrpc_error (id, -32602, region_error);
	}

	const std::shared_ptr<ARDOUR::Playlist> playlist = region->playlist ();
	if (!playlist) {
		return jsonrpc_error (id, -32000, "Region has no playlist");
	}
	if (region->locked ()) {
		return jsonrpc_error (id, -32602, "Region is locked");
	}

	samplepos_t split_sample = _session.transport_sample ();
	std::string split_origin = "playhead";
	if (sample_opt) {
		split_sample = (samplepos_t)*sample_opt;
		split_origin = "sample";
	} else if (have_bbt_target) {
		split_sample = bbt_sample;
		split_origin = "bbt";
	}

	const samplepos_t region_start_sample = region->position_sample ();
	const samplepos_t region_end_sample   = region_start_sample + region->length_samples ();
	if (split_sample <= region_start_sample || split_sample >= region_end_sample) {
		std::ostringstream structured;
		structured << "{\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
		           << ",\"name\":\"" << json_escape (region->name ()) << "\""
		           << ",\"type\":\"" << json_escape (region->data_type ().to_string ()) << "\""
		           << ",\"playlistId\":\"" << json_escape (playlist->id ().to_s ()) << "\""
		           << ",\"resolvedVia\":\"" << json_escape (region_resolved_via) << "\""
		           << ",\"split\":false"
		           << ",\"reason\":\"split point outside region body\""
		           << ",\"splitOrigin\":\"" << json_escape (split_origin) << "\""
		           << ",\"splitSample\":" << split_sample
		           << ",\"splitBbt\":" << bbt_json_at_sample (split_sample)
		           << ",\"regionStartSample\":" << region_start_sample
		           << ",\"regionEndSample\":" << region_end_sample
		           << ",\"regionStartBbt\":" << bbt_json_at_sample (region_start_sample)
		           << ",\"regionEndBbt\":" << bbt_json_at_sample (region_end_sample)
		           << ",\"createdRegions\":[]}";

		return jsonrpc_result (
		    id,
		    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Region unchanged\"}],\"structuredContent\":") + structured.str () + "}");
	}

	std::vector<std::string> playlist_region_ids_before;
	{
		const ARDOUR::RegionList& existing = playlist->region_list_property ().rlist ();
		for (ARDOUR::RegionList::const_iterator i = existing.begin (); i != existing.end (); ++i) {
			if (*i) {
				playlist_region_ids_before.push_back ((*i)->id ().to_s ());
			}
		}
	}

	_session.begin_reversible_command ("split region");
	playlist->clear_changes ();
	playlist->split_region (region, Temporal::timepos_t (split_sample));
	_session.add_command (new PBD::StatefulDiffCommand (playlist));
	_session.commit_reversible_command ();

	std::vector<std::shared_ptr<ARDOUR::Region>> created_regions;
	bool                                         source_region_remaining = false;
	{
		const ARDOUR::RegionList& after = playlist->region_list_property ().rlist ();
		for (ARDOUR::RegionList::const_iterator i = after.begin (); i != after.end (); ++i) {
			if (!*i) {
				continue;
			}

			const std::string candidate_id = (*i)->id ().to_s ();
			if (candidate_id == region->id ().to_s ()) {
				source_region_remaining = true;
			}

			if (std::find (playlist_region_ids_before.begin (), playlist_region_ids_before.end (), candidate_id) == playlist_region_ids_before.end ()) {
				created_regions.push_back (*i);
			}
		}
	}

	std::sort (
	    created_regions.begin (),
	    created_regions.end (),
	    [] (const std::shared_ptr<ARDOUR::Region>& a, const std::shared_ptr<ARDOUR::Region>& b) {
		    if (a->position_sample () != b->position_sample ()) {
			    return a->position_sample () < b->position_sample ();
		    }
		    return a->id () < b->id ();
	    });

	const bool         split_performed = (created_regions.size () >= 2) && !source_region_remaining;
	std::ostringstream structured;
	structured << "{\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
	           << ",\"name\":\"" << json_escape (region->name ()) << "\""
	           << ",\"type\":\"" << json_escape (region->data_type ().to_string ()) << "\""
	           << ",\"playlistId\":\"" << json_escape (playlist->id ().to_s ()) << "\""
	           << ",\"resolvedVia\":\"" << json_escape (region_resolved_via) << "\""
	           << ",\"split\":" << (split_performed ? "true" : "false")
	           << ",\"splitOrigin\":\"" << json_escape (split_origin) << "\""
	           << ",\"splitSample\":" << split_sample
	           << ",\"splitBbt\":" << bbt_json_at_sample (split_sample)
	           << ",\"regionStartSample\":" << region_start_sample
	           << ",\"regionEndSample\":" << region_end_sample
	           << ",\"regionStartBbt\":" << bbt_json_at_sample (region_start_sample)
	           << ",\"regionEndBbt\":" << bbt_json_at_sample (region_end_sample)
	           << ",\"sourceRegionRemoved\":" << (source_region_remaining ? "false" : "true")
	           << ",\"createdRegions\":[";

	for (size_t i = 0; i < created_regions.size (); ++i) {
		if (i > 0) {
			structured << ",";
		}
		const samplepos_t created_start_sample = created_regions[i]->position_sample ();
		const samplepos_t created_end_sample   = created_start_sample + created_regions[i]->length_samples ();
		structured << "{\"regionId\":\"" << json_escape (created_regions[i]->id ().to_s ()) << "\""
		           << ",\"name\":\"" << json_escape (created_regions[i]->name ()) << "\""
		           << ",\"type\":\"" << json_escape (created_regions[i]->data_type ().to_string ()) << "\""
		           << ",\"startSample\":" << created_start_sample
		           << ",\"endSample\":" << created_end_sample
		           << ",\"lengthSamples\":" << created_regions[i]->length_samples ()
		           << ",\"startBbt\":" << bbt_json_at_sample (created_start_sample)
		           << ",\"endBbt\":" << bbt_json_at_sample (created_end_sample)
		           << "}";
	}
	structured << "]}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + (split_performed ? "Region split" : "Region unchanged") + "\"}],\"structuredContent\":" + structured.str () + "}");
}

static std::string
handle_region_resize_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session = session;

	Temporal::TempoMap::fetch ();

	samplepos_t requested_start_boundary = 0;
	samplepos_t requested_end_boundary   = 0;
	bool        have_start_boundary      = false;
	bool        have_end_boundary        = false;
	std::string boundary_error;

	if (!parse_optional_timeline_boundary_sample (
	        root, "params.arguments",
	        "startSample", "startBar", "startBeat",
	        requested_start_boundary, have_start_boundary, boundary_error)) {
		return jsonrpc_error (id, -32602, boundary_error);
	}
	if (!parse_optional_timeline_boundary_sample (
	        root, "params.arguments",
	        "endSample", "endBar", "endBeat",
	        requested_end_boundary, have_end_boundary, boundary_error)) {
		return jsonrpc_error (id, -32602, boundary_error);
	}
	if (!have_start_boundary && !have_end_boundary) {
		return jsonrpc_error (id, -32602, "Provide at least one boundary (startSample/startBar+startBeat and/or endSample/endBar+endBeat)");
	}

	std::shared_ptr<ARDOUR::Region> region;
	std::string                     region_resolved_via;
	std::string                     region_error;
	if (!resolve_region_argument_or_selected_at_playhead (_session, root, "params.arguments", region, region_resolved_via, region_error)) {
		return jsonrpc_error (id, -32602, region_error);
	}
	const std::shared_ptr<ARDOUR::Playlist> playlist = region->playlist ();
	if (!playlist) {
		return jsonrpc_error (id, -32000, "Region has no playlist");
	}
	if (region->locked ()) {
		return jsonrpc_error (id, -32602, "Region is locked");
	}

	const samplepos_t previous_start_sample  = region->position_sample ();
	const samplepos_t previous_end_sample    = previous_start_sample + region->length_samples ();
	const samplepos_t requested_start_sample = have_start_boundary ? requested_start_boundary : previous_start_sample;
	const samplepos_t requested_end_sample   = have_end_boundary ? requested_end_boundary : previous_end_sample;

	if (requested_end_sample <= requested_start_sample) {
		return jsonrpc_error (id, -32602, "Invalid region bounds: end must be greater than start");
	}

	const ARDOUR::Trimmable::CanTrim can_trim   = region->can_trim ();
	const int                        trim_flags = (int)can_trim;
	if (requested_start_sample < previous_start_sample && !(trim_flags & ARDOUR::Trimmable::FrontTrimEarlier)) {
		return jsonrpc_error (id, -32602, "Region front cannot be trimmed earlier");
	}
	if (requested_start_sample > previous_start_sample && !(trim_flags & ARDOUR::Trimmable::FrontTrimLater)) {
		return jsonrpc_error (id, -32602, "Region front cannot be trimmed later");
	}
	if (requested_end_sample < previous_end_sample && !(trim_flags & ARDOUR::Trimmable::EndTrimEarlier)) {
		return jsonrpc_error (id, -32602, "Region end cannot be trimmed earlier");
	}
	if (requested_end_sample > previous_end_sample && !(trim_flags & ARDOUR::Trimmable::EndTrimLater)) {
		return jsonrpc_error (id, -32602, "Region end cannot be trimmed later");
	}

	if (requested_start_sample != previous_start_sample || requested_end_sample != previous_end_sample) {
		_session.begin_reversible_command ("resize region");
		region->clear_changes ();
		region->trim_to (
		    Temporal::timepos_t (requested_start_sample),
		    Temporal::timepos_t (requested_start_sample).distance (Temporal::timepos_t (requested_end_sample)));
		_session.add_command (new PBD::StatefulDiffCommand (region));
		_session.commit_reversible_command ();
	}

	const samplepos_t resized_start_sample = region->position_sample ();
	const samplepos_t resized_end_sample   = resized_start_sample + region->length_samples ();
	const bool        resized              = (resized_start_sample != previous_start_sample) || (resized_end_sample != previous_end_sample);

	std::ostringstream structured;
	structured << "{\"regionId\":\"" << json_escape (region->id ().to_s ()) << "\""
	           << ",\"name\":\"" << json_escape (region->name ()) << "\""
	           << ",\"type\":\"" << json_escape (region->data_type ().to_string ()) << "\""
	           << ",\"playlistId\":\"" << json_escape (playlist->id ().to_s ()) << "\""
	           << ",\"resolvedVia\":\"" << json_escape (region_resolved_via) << "\""
	           << ",\"resized\":" << (resized ? "true" : "false")
	           << ",\"previousStartSample\":" << previous_start_sample
	           << ",\"previousEndSample\":" << previous_end_sample
	           << ",\"requestedStartSample\":" << requested_start_sample
	           << ",\"requestedEndSample\":" << requested_end_sample
	           << ",\"startSample\":" << resized_start_sample
	           << ",\"endSample\":" << resized_end_sample
	           << ",\"lengthSamples\":" << region->length_samples ()
	           << ",\"previousStartBbt\":" << bbt_json_at_sample (previous_start_sample)
	           << ",\"previousEndBbt\":" << bbt_json_at_sample (previous_end_sample)
	           << ",\"requestedStartBbt\":" << bbt_json_at_sample (requested_start_sample)
	           << ",\"requestedEndBbt\":" << bbt_json_at_sample (requested_end_sample)
	           << ",\"startBbt\":" << bbt_json_at_sample (resized_start_sample)
	           << ",\"endBbt\":" << bbt_json_at_sample (resized_end_sample)
	           << ",\"requested\":{";

	const std::optional<int64_t> req_start_sample_opt = get_optional_std<int64_t> (root, "params.arguments.startSample");
	const std::optional<int>     req_start_bar_opt    = get_optional_std<int> (root, "params.arguments.startBar");
	const std::optional<double>  req_start_beat_opt   = get_optional_std<double> (root, "params.arguments.startBeat");
	const std::optional<int64_t> req_end_sample_opt   = get_optional_std<int64_t> (root, "params.arguments.endSample");
	const std::optional<int>     req_end_bar_opt      = get_optional_std<int> (root, "params.arguments.endBar");
	const std::optional<double>  req_end_beat_opt     = get_optional_std<double> (root, "params.arguments.endBeat");

	structured << "\"start\":{"
	           << "\"sample\":";
	if (req_start_sample_opt) {
		structured << *req_start_sample_opt;
	} else {
		structured << "null";
	}
	structured << ",\"bar\":";
	if (req_start_bar_opt) {
		structured << *req_start_bar_opt;
	} else {
		structured << "null";
	}
	structured << ",\"beat\":";
	if (req_start_beat_opt) {
		structured << *req_start_beat_opt;
	} else {
		structured << "null";
	}
	structured << "},\"end\":{"
	           << "\"sample\":";
	if (req_end_sample_opt) {
		structured << *req_end_sample_opt;
	} else {
		structured << "null";
	}
	structured << ",\"bar\":";
	if (req_end_bar_opt) {
		structured << *req_end_bar_opt;
	} else {
		structured << "null";
	}
	structured << ",\"beat\":";
	if (req_end_beat_opt) {
		structured << *req_end_beat_opt;
	} else {
		structured << "null";
	}
	structured << "}}}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + (resized ? "Region resized" : "Region unchanged") + "\"}],\"structuredContent\":" + structured.str () + "}");
}

static std::string
handle_region_copy_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session = session;

	Temporal::TempoMap::fetch ();

	const std::string target_track_id = root.get<std::string> ("params.arguments.trackId", "");

	const std::optional<int64_t> sample_opt        = get_optional_std<int64_t> (root, "params.arguments.sample");
	const std::optional<int64_t> delta_samples_opt = get_optional_std<int64_t> (root, "params.arguments.deltaSamples");
	const std::optional<double>  delta_beats_opt   = get_optional_std<double> (root, "params.arguments.deltaBeats");

	samplepos_t bbt_sample      = 0;
	bool        have_bbt_target = false;
	std::string bbt_error;
	if (!parse_optional_bbt_target_sample (root, "params.arguments", bbt_sample, have_bbt_target, bbt_error)) {
		return jsonrpc_error (id, -32602, bbt_error);
	}

	if (sample_opt && *sample_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid sample (expected >= 0)");
	}
	if (delta_beats_opt && !std::isfinite (*delta_beats_opt)) {
		return jsonrpc_error (id, -32602, "Invalid deltaBeats (expected finite number)");
	}

	int target_mode_count = 0;
	if (sample_opt) {
		++target_mode_count;
	}
	if (have_bbt_target) {
		++target_mode_count;
	}
	if (delta_samples_opt) {
		++target_mode_count;
	}
	if (delta_beats_opt) {
		++target_mode_count;
	}
	if (target_mode_count != 1) {
		return jsonrpc_error (id, -32602, "Provide exactly one target: sample, bar+beat, deltaSamples, or deltaBeats");
	}

	std::shared_ptr<ARDOUR::Region> region;
	std::string                     region_resolved_via;
	std::string                     region_error;
	if (!resolve_region_argument_or_selected_at_playhead (_session, root, "params.arguments", region, region_resolved_via, region_error)) {
		return jsonrpc_error (id, -32602, region_error);
	}

	const std::shared_ptr<ARDOUR::Playlist> source_playlist = region->playlist ();
	if (!source_playlist) {
		return jsonrpc_error (id, -32000, "Region has no playlist");
	}

	std::shared_ptr<ARDOUR::Track>    target_track;
	std::shared_ptr<ARDOUR::Playlist> target_playlist = source_playlist;
	if (!target_track_id.empty ()) {
		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (_session, target_track_id);
		target_track                               = std::dynamic_pointer_cast<ARDOUR::Track> (route);
		if (!target_track) {
			return jsonrpc_error (id, -32602, "trackId is not a track");
		}

		target_playlist = target_track->playlist ();
		if (!target_playlist) {
			return jsonrpc_error (id, -32000, "Destination track has no playlist");
		}
	}

	if (target_playlist->data_type () != region->data_type ()) {
		return jsonrpc_error (id, -32602, "Region type does not match destination track type");
	}

	const samplepos_t source_start_sample    = region->position_sample ();
	samplepos_t       requested_start_sample = source_start_sample;
	std::string       copy_origin            = "none";

	if (sample_opt) {
		requested_start_sample = (samplepos_t)*sample_opt;
		copy_origin            = "sample";
	} else if (have_bbt_target) {
		requested_start_sample = bbt_sample;
		copy_origin            = "bbt";
	} else if (delta_samples_opt) {
		const int64_t current = (int64_t)source_start_sample;
		const int64_t delta   = *delta_samples_opt;
		if ((delta > 0 && current > (LLONG_MAX - delta)) || (delta < 0 && current < (LLONG_MIN - delta))) {
			return jsonrpc_error (id, -32602, "deltaSamples overflow");
		}
		const int64_t target = current + delta;
		if (target < 0) {
			return jsonrpc_error (id, -32602, "Resulting position is before session start");
		}
		requested_start_sample = (samplepos_t)target;
		copy_origin            = "deltaSamples";
	} else {
		const Temporal::Beats current_quarters = Temporal::TempoMap::use ()->quarters_at (Temporal::timepos_t (source_start_sample));
		const Temporal::Beats target_quarters  = current_quarters + Temporal::Beats::from_double (*delta_beats_opt);
		if (target_quarters < Temporal::Beats ()) {
			return jsonrpc_error (id, -32602, "Resulting position is before session start");
		}
		requested_start_sample = Temporal::TempoMap::use ()->sample_at (target_quarters);
		copy_origin            = "deltaBeats";
	}

	const bool                            cross_track = target_playlist != source_playlist;
	const std::shared_ptr<ARDOUR::Region> region_copy = ARDOUR::RegionFactory::create (region, true);
	if (!region_copy) {
		return jsonrpc_error (id, -32000, "Failed to create region copy");
	}

	std::vector<std::string> target_region_ids_before;
	{
		const ARDOUR::RegionList& existing = target_playlist->region_list_property ().rlist ();
		for (ARDOUR::RegionList::const_iterator i = existing.begin (); i != existing.end (); ++i) {
			target_region_ids_before.push_back ((*i)->id ().to_s ());
		}
	}

	_session.begin_reversible_command ("copy region");
	target_playlist->clear_changes ();
	target_playlist->clear_owned_changes ();
	target_playlist->add_region (region_copy, Temporal::timepos_t (requested_start_sample), 1.0, false);
	target_playlist->rdiff_and_add_command (&_session);
	_session.commit_reversible_command ();

	std::shared_ptr<ARDOUR::Region> inserted_region;
	{
		const ARDOUR::RegionList& after = target_playlist->region_list_property ().rlist ();
		for (ARDOUR::RegionList::const_iterator i = after.begin (); i != after.end (); ++i) {
			const std::string candidate_id = (*i)->id ().to_s ();
			if (std::find (target_region_ids_before.begin (), target_region_ids_before.end (), candidate_id) == target_region_ids_before.end ()) {
				inserted_region = *i;
				break;
			}
		}
	}

	const std::shared_ptr<ARDOUR::Region> copied_region       = inserted_region ? inserted_region : region_copy;
	const samplepos_t                     copied_start_sample = copied_region->position_sample ();
	const samplepos_t                     copied_end_sample   = copied_start_sample + copied_region->length_samples ();

	std::ostringstream structured;
	structured << "{\"regionId\":\"" << json_escape (copied_region->id ().to_s ()) << "\""
	           << ",\"sourceRegionId\":\"" << json_escape (region->id ().to_s ()) << "\""
	           << ",\"name\":\"" << json_escape (copied_region->name ()) << "\""
	           << ",\"type\":\"" << json_escape (copied_region->data_type ().to_string ()) << "\""
	           << ",\"playlistId\":\"" << json_escape (target_playlist->id ().to_s ()) << "\""
	           << ",\"sourcePlaylistId\":\"" << json_escape (source_playlist->id ().to_s ()) << "\""
	           << ",\"resolvedVia\":\"" << json_escape (region_resolved_via) << "\""
	           << ",\"trackId\":";
	if (target_track) {
		structured << "\"" << json_escape (target_track->id ().to_s ()) << "\"";
	} else {
		structured << "null";
	}
	structured << ",\"lengthSamples\":" << copied_region->length_samples ()
	           << ",\"crossTrack\":" << (cross_track ? "true" : "false")
	           << ",\"copyOrigin\":\"" << json_escape (copy_origin) << "\""
	           << ",\"copied\":true"
	           << ",\"sourceStartSample\":" << source_start_sample
	           << ",\"requestedStartSample\":" << requested_start_sample
	           << ",\"startSample\":" << copied_start_sample
	           << ",\"endSample\":" << copied_end_sample
	           << ",\"sourceStartBbt\":" << bbt_json_at_sample (source_start_sample)
	           << ",\"requestedStartBbt\":" << bbt_json_at_sample (requested_start_sample)
	           << ",\"startBbt\":" << bbt_json_at_sample (copied_start_sample)
	           << ",\"endBbt\":" << bbt_json_at_sample (copied_end_sample)
	           << ",\"requested\":{";
	if (sample_opt) {
		structured << "\"sample\":" << *sample_opt
		           << ",\"bar\":null,\"beat\":null,\"deltaSamples\":null,\"deltaBeats\":null";
	} else if (have_bbt_target) {
		const int    req_bar  = root.get<int> ("params.arguments.bar", 0);
		const double req_beat = root.get<double> ("params.arguments.beat", 0.0);
		structured << "\"sample\":null"
		           << ",\"bar\":" << req_bar
		           << ",\"beat\":" << req_beat
		           << ",\"deltaSamples\":null,\"deltaBeats\":null";
	} else if (delta_samples_opt) {
		structured << "\"sample\":null,\"bar\":null,\"beat\":null"
		           << ",\"deltaSamples\":" << *delta_samples_opt
		           << ",\"deltaBeats\":null";
	} else {
		structured << "\"sample\":null,\"bar\":null,\"beat\":null,\"deltaSamples\":null"
		           << ",\"deltaBeats\":" << *delta_beats_opt;
	}
	structured << ",\"trackId\":";
	if (!target_track_id.empty ()) {
		structured << "\"" << json_escape (target_track_id) << "\"";
	} else {
		structured << "null";
	}
	structured << "}}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"Region copied\"}],\"structuredContent\":") + structured.str () + "}");
}

static std::string
handle_region_move_tool (ARDOUR::Session& session, pt::ptree& root, const std::string& id)
{
	ARDOUR::Session& _session = session;

	Temporal::TempoMap::fetch ();

	const std::string target_track_id = root.get<std::string> ("params.arguments.trackId", "");

	const std::optional<int64_t> sample_opt        = get_optional_std<int64_t> (root, "params.arguments.sample");
	const std::optional<int64_t> delta_samples_opt = get_optional_std<int64_t> (root, "params.arguments.deltaSamples");
	const std::optional<double>  delta_beats_opt   = get_optional_std<double> (root, "params.arguments.deltaBeats");

	samplepos_t bbt_sample      = 0;
	bool        have_bbt_target = false;
	std::string bbt_error;
	if (!parse_optional_bbt_target_sample (root, "params.arguments", bbt_sample, have_bbt_target, bbt_error)) {
		return jsonrpc_error (id, -32602, bbt_error);
	}

	if (sample_opt && *sample_opt < 0) {
		return jsonrpc_error (id, -32602, "Invalid sample (expected >= 0)");
	}
	if (delta_beats_opt && !std::isfinite (*delta_beats_opt)) {
		return jsonrpc_error (id, -32602, "Invalid deltaBeats (expected finite number)");
	}

	int target_mode_count = 0;
	if (sample_opt) {
		++target_mode_count;
	}
	if (have_bbt_target) {
		++target_mode_count;
	}
	if (delta_samples_opt) {
		++target_mode_count;
	}
	if (delta_beats_opt) {
		++target_mode_count;
	}
	if (target_mode_count != 1) {
		return jsonrpc_error (id, -32602, "Provide exactly one target: sample, bar+beat, deltaSamples, or deltaBeats");
	}

	std::shared_ptr<ARDOUR::Region> region;
	std::string                     region_resolved_via;
	std::string                     region_error;
	if (!resolve_region_argument_or_selected_at_playhead (_session, root, "params.arguments", region, region_resolved_via, region_error)) {
		return jsonrpc_error (id, -32602, region_error);
	}

	const std::shared_ptr<ARDOUR::Playlist> source_playlist = region->playlist ();
	if (!source_playlist) {
		return jsonrpc_error (id, -32000, "Region has no playlist");
	}
	if (!region->can_move ()) {
		return jsonrpc_error (id, -32602, "Region is locked or position-locked");
	}

	std::shared_ptr<ARDOUR::Track>    target_track;
	std::shared_ptr<ARDOUR::Playlist> target_playlist = source_playlist;
	if (!target_track_id.empty ()) {
		const std::shared_ptr<ARDOUR::Route> route = route_by_mcp_id (_session, target_track_id);
		target_track                               = std::dynamic_pointer_cast<ARDOUR::Track> (route);
		if (!target_track) {
			return jsonrpc_error (id, -32602, "trackId is not a track");
		}

		target_playlist = target_track->playlist ();
		if (!target_playlist) {
			return jsonrpc_error (id, -32000, "Destination track has no playlist");
		}
	}

	if (target_playlist->data_type () != region->data_type ()) {
		return jsonrpc_error (id, -32602, "Region type does not match destination track type");
	}

	const samplepos_t previous_start_sample  = region->position_sample ();
	samplepos_t       requested_start_sample = previous_start_sample;
	std::string       move_origin            = "none";

	if (sample_opt) {
		requested_start_sample = (samplepos_t)*sample_opt;
		move_origin            = "sample";
	} else if (have_bbt_target) {
		requested_start_sample = bbt_sample;
		move_origin            = "bbt";
	} else if (delta_samples_opt) {
		const int64_t current = (int64_t)previous_start_sample;
		const int64_t delta   = *delta_samples_opt;
		if ((delta > 0 && current > (LLONG_MAX - delta)) || (delta < 0 && current < (LLONG_MIN - delta))) {
			return jsonrpc_error (id, -32602, "deltaSamples overflow");
		}
		const int64_t target = current + delta;
		if (target < 0) {
			return jsonrpc_error (id, -32602, "Resulting position is before session start");
		}
		requested_start_sample = (samplepos_t)target;
		move_origin            = "deltaSamples";
	} else {
		const Temporal::Beats current_quarters = Temporal::TempoMap::use ()->quarters_at (Temporal::timepos_t (previous_start_sample));
		const Temporal::Beats target_quarters  = current_quarters + Temporal::Beats::from_double (*delta_beats_opt);
		if (target_quarters < Temporal::Beats ()) {
			return jsonrpc_error (id, -32602, "Resulting position is before session start");
		}
		requested_start_sample = Temporal::TempoMap::use ()->sample_at (target_quarters);
		move_origin            = "deltaBeats";
	}

	const bool                        cross_playlist_move = target_playlist != source_playlist;
	std::shared_ptr<ARDOUR::Region>   moved_region        = region;
	std::shared_ptr<ARDOUR::Playlist> moved_playlist      = source_playlist;

	if (cross_playlist_move) {
		const std::shared_ptr<ARDOUR::Region> region_copy = ARDOUR::RegionFactory::create (region, true);
		if (!region_copy) {
			return jsonrpc_error (id, -32000, "Failed to create region copy for cross-track move");
		}

		std::vector<std::string> target_region_ids_before;
		{
			const ARDOUR::RegionList& existing = target_playlist->region_list_property ().rlist ();
			for (ARDOUR::RegionList::const_iterator i = existing.begin (); i != existing.end (); ++i) {
				target_region_ids_before.push_back ((*i)->id ().to_s ());
			}
		}

		_session.begin_reversible_command ("move region");
		source_playlist->clear_changes ();
		source_playlist->clear_owned_changes ();
		target_playlist->clear_changes ();
		target_playlist->clear_owned_changes ();
		target_playlist->add_region (region_copy, Temporal::timepos_t (requested_start_sample), 1.0, false);
		source_playlist->remove_region (region);
		target_playlist->rdiff_and_add_command (&_session);
		source_playlist->rdiff_and_add_command (&_session);
		_session.commit_reversible_command ();

		std::shared_ptr<ARDOUR::Region> inserted_region;
		{
			const ARDOUR::RegionList& after = target_playlist->region_list_property ().rlist ();
			for (ARDOUR::RegionList::const_iterator i = after.begin (); i != after.end (); ++i) {
				const std::string candidate_id = (*i)->id ().to_s ();
				if (std::find (target_region_ids_before.begin (), target_region_ids_before.end (), candidate_id) == target_region_ids_before.end ()) {
					inserted_region = *i;
					break;
				}
			}
		}

		moved_region = inserted_region ? inserted_region : region_copy;
		/* RegionFactory::create() auto-generates a new name.
		 * For cross-track move we preserve the original name.
		 */
		moved_region->set_name (region->name ());
		moved_playlist = target_playlist;
	} else if (requested_start_sample != previous_start_sample) {
		_session.begin_reversible_command ("move region");
		region->clear_changes ();
		region->set_position (Temporal::timepos_t (requested_start_sample));
		_session.add_command (new PBD::StatefulDiffCommand (region));
		_session.commit_reversible_command ();
	}

	const samplepos_t moved_start_sample = moved_region->position_sample ();
	const samplepos_t moved_end_sample   = moved_start_sample + moved_region->length_samples ();
	const bool        moved              = cross_playlist_move || moved_start_sample != previous_start_sample;

	std::ostringstream structured;
	structured << "{\"regionId\":\"" << json_escape (moved_region->id ().to_s ()) << "\""
	           << ",\"sourceRegionId\":\"" << json_escape (region->id ().to_s ()) << "\""
	           << ",\"name\":\"" << json_escape (moved_region->name ()) << "\""
	           << ",\"type\":\"" << json_escape (moved_region->data_type ().to_string ()) << "\""
	           << ",\"playlistId\":\"" << json_escape (moved_playlist->id ().to_s ()) << "\""
	           << ",\"sourcePlaylistId\":\"" << json_escape (source_playlist->id ().to_s ()) << "\""
	           << ",\"resolvedVia\":\"" << json_escape (region_resolved_via) << "\""
	           << ",\"trackId\":";
	if (target_track) {
		structured << "\"" << json_escape (target_track->id ().to_s ()) << "\"";
	} else {
		structured << "null";
	}
	structured << ",\"lengthSamples\":" << moved_region->length_samples ()
	           << ",\"crossTrack\":" << (cross_playlist_move ? "true" : "false")
	           << ",\"moveOrigin\":\"" << json_escape (move_origin) << "\""
	           << ",\"moved\":" << (moved ? "true" : "false")
	           << ",\"previousStartSample\":" << previous_start_sample
	           << ",\"requestedStartSample\":" << requested_start_sample
	           << ",\"startSample\":" << moved_start_sample
	           << ",\"endSample\":" << moved_end_sample
	           << ",\"previousStartBbt\":" << bbt_json_at_sample (previous_start_sample)
	           << ",\"requestedStartBbt\":" << bbt_json_at_sample (requested_start_sample)
	           << ",\"startBbt\":" << bbt_json_at_sample (moved_start_sample)
	           << ",\"endBbt\":" << bbt_json_at_sample (moved_end_sample)
	           << ",\"requested\":{";
	if (sample_opt) {
		structured << "\"sample\":" << *sample_opt
		           << ",\"bar\":null,\"beat\":null,\"deltaSamples\":null,\"deltaBeats\":null";
	} else if (have_bbt_target) {
		const int    req_bar  = root.get<int> ("params.arguments.bar", 0);
		const double req_beat = root.get<double> ("params.arguments.beat", 0.0);
		structured << "\"sample\":null"
		           << ",\"bar\":" << req_bar
		           << ",\"beat\":" << req_beat
		           << ",\"deltaSamples\":null,\"deltaBeats\":null";
	} else if (delta_samples_opt) {
		structured << "\"sample\":null,\"bar\":null,\"beat\":null"
		           << ",\"deltaSamples\":" << *delta_samples_opt
		           << ",\"deltaBeats\":null";
	} else {
		structured << "\"sample\":null,\"bar\":null,\"beat\":null,\"deltaSamples\":null"
		           << ",\"deltaBeats\":" << *delta_beats_opt;
	}
	structured << ",\"trackId\":";
	if (!target_track_id.empty ()) {
		structured << "\"" << json_escape (target_track_id) << "\"";
	} else {
		structured << "null";
	}
	structured << "}}";

	return jsonrpc_result (
	    id,
	    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + (moved ? "Region moved" : "Region unchanged") + "\"}],\"structuredContent\":" + structured.str () + "}");
}

static bool
dispatch_midi_region_tool_call (ARDOUR::Session& session, const std::string& tool_name, pt::ptree& root, const std::string& id, std::string& response)
{
	if (tool_name == "midi_region/add") {
		response = handle_midi_region_add_tool (session, root, id);
		return true;
	}
	if (tool_name == "midi_note/add") {
		response = handle_midi_note_add_tool (session, root, id);
		return true;
	}
	if (tool_name == "midi_note/list") {
		response = handle_midi_note_list_tool (session, root, id);
		return true;
	}
	if (tool_name == "midi_note/edit") {
		response = handle_midi_note_edit_tool (session, root, id);
		return true;
	}
	if (tool_name == "midi_note/import_json") {
		response = handle_midi_note_import_json_tool (session, root, id);
		return true;
	}
	if (tool_name == "midi_note/get_json") {
		response = handle_midi_note_get_json_tool (session, root, id);
		return true;
	}
	if (tool_name == "region/get_info") {
		response = handle_region_get_info_tool (session, root, id);
		return true;
	}
	if (tool_name == "region/set_gain") {
		response = handle_region_set_gain_tool (session, root, id);
		return true;
	}
	if (tool_name == "region/normalize") {
		response = handle_region_normalize_tool (session, root, id);
		return true;
	}
	if (tool_name == "region/split") {
		response = handle_region_split_tool (session, root, id);
		return true;
	}
	if (tool_name == "region/resize") {
		response = handle_region_resize_tool (session, root, id);
		return true;
	}
	if (tool_name == "region/copy") {
		response = handle_region_copy_tool (session, root, id);
		return true;
	}
	if (tool_name == "region/move") {
		response = handle_region_move_tool (session, root, id);
		return true;
	}

	return false;
}

std::string
MCPHttpServer::dispatch_jsonrpc (const std::string& payload) const
{
	pt::ptree          root;
	std::istringstream is (payload);
	const int          dbg = debug_level ();

	try {
		pt::read_json (is, root);
	} catch (...) {
		if (dbg >= 1) {
			PBD::warning << "MCPHttp: JSON parse error" << endmsg;
		}
		return jsonrpc_error ("null", -32700, "Parse error");
	}

	std::string method = root.get<std::string> ("method", "");
	std::string id     = jsonrpc_id (root);
	const bool  has_id = has_jsonrpc_id (root);

	if (dbg >= 2) {
		PBD::info << "MCPHttp: request payload: " << payload << endmsg;
	}
	if (dbg >= 1) {
		if (method == "tools/call") {
			const std::string requested_tool = canonical_tool_name (root.get<std::string> ("params.name", ""));
			PBD::info << "MCPHttp: tools/call " << requested_tool << endmsg;
		} else {
			PBD::info << "MCPHttp: " << method << endmsg;
		}
	}

	if (method.empty ()) {
		return jsonrpc_error (id, -32600, "Invalid Request");
	}

	if (method == "initialize") {
		return jsonrpc_result (
		    id,
		    "{\"protocolVersion\":\"2025-03-26\","
		    "\"capabilities\":{\"tools\":{\"listChanged\":false}},"
		    "\"serverInfo\":{\"name\":\"ardour-mcp-http\",\"version\":\"0.1.0\"}}");
	}

	if (method == "notifications/initialized" && !has_id) {
		/* JSON-RPC notification: no response body. */
		return std::string ();
	}

	if (method == "ping" || method == "notifications/initialized") {
		return jsonrpc_result (id, "{}");
	}

	if (method == "tools/list") {
		static constexpr std::string_view tools_list{
#include "tools_json.inc"
		};

		return jsonrpc_result (
		    id,
		    std::string (tools_list));
	}

	if (method == "tools/call") {
		std::string tool_name = canonical_tool_name (root.get<std::string> ("params.name", ""));
		if (tool_name == "hello_world") {
			std::string caller = root.get<std::string> ("params.arguments.name", "");
			std::string text   = "Hello from Ardour";
			if (!caller.empty ()) {
				text += ", " + caller;
			}
			text += " (session: " + _session.name () + ")";

			return jsonrpc_result (
			    id,
			    std::string ("{\"content\":[{\"type\":\"text\",\"text\":\"") + json_escape (text) + "\"}]}");
		}

		std::string track_tool_response;
		if (dispatch_track_tool_call (_session, tool_name, root, id, track_tool_response)) {
			return track_tool_response;
		}

		std::string session_tool_response;
		if (dispatch_session_tool_call (_session, tool_name, root, id, session_tool_response)) {
			return session_tool_response;
		}

		std::string transport_tool_response;
		if (dispatch_transport_tool_call (_session, _event_loop, tool_name, root, id, transport_tool_response)) {
			return transport_tool_response;
		}

		std::string markers_tool_response;
		if (dispatch_markers_tool_call (_session, tool_name, root, id, markers_tool_response)) {
			return markers_tool_response;
		}

		std::string tracks_tool_response;
		if (dispatch_tracks_tool_call (_session, tool_name, root, id, tracks_tool_response)) {
			return tracks_tool_response;
		}

		std::string plugin_tool_response;
		if (dispatch_plugin_tool_call (_session, _event_loop, tool_name, root, id, plugin_tool_response)) {
			return plugin_tool_response;
		}

		std::string hypnomix_tool_response;
		if (dispatch_hypnomix_tool_call (_session, _event_loop, tool_name, root, id, hypnomix_tool_response)) {
			return hypnomix_tool_response;
		}

		std::string hx_groups_tool_response; /* Hypnomix: sidechains and group tracks */
		if (dispatch_hx_groups_tool_call (_session, _event_loop, tool_name, root, id, hx_groups_tool_response)) {
			return hx_groups_tool_response;
		}

		std::string hx2_tool_response; /* Hypnomix (meters branch): meter stream, track bounce, song card */
		if (dispatch_hx2_tool_call (_session, _event_loop, tool_name, root, id, hx2_tool_response)) {
			return hx2_tool_response;
		}

		std::string hx_stems_tool_response; /* Hypnomix: stems_export */
		if (dispatch_hx_stems_tool_call (_session, _event_loop, tool_name, root, id, hx_stems_tool_response)) {
			return hx_stems_tool_response;
		}

		/* Hypnomix: audio I/O routing and monitoring */
		std::string hxio_tool_response;
		if (dispatch_hxio_tool_call (_session, _event_loop, tool_name, root, id, hxio_tool_response)) {
			return hxio_tool_response;
		}

		/* Hypnomix: cues (Session view clips) and A/B playlists */
		std::string hypnomix_cue_tool_response;
		if (dispatch_hypnomix_cue_tool_call (_session, _event_loop, tool_name, root, id, hypnomix_cue_tool_response)) {
			return hypnomix_cue_tool_response;
		}

		/* Hypnomix: MIDI input ports and the per-note monitor */
		std::string hxm_tool_response;
		if (dispatch_hxm_tool_call (_session, _event_loop, tool_name, root, id, hxm_tool_response)) {
			return hxm_tool_response;
		}

		std::string hx_mpe_tool_response; /* Hypnomix: track MPE mode */
		if (dispatch_hx_mpe_tool_call (_session, _event_loop, tool_name, root, id, hx_mpe_tool_response)) {
			return hx_mpe_tool_response;
		}

		std::string hx_auto_tool_response; /* Hypnomix: automation */
		if (dispatch_hx_auto_tool_call (_session, _event_loop, tool_name, root, id, hx_auto_tool_response)) {
			return hx_auto_tool_response;
		}

		std::string hx_tempo_tool_response; /* Hypnomix: tempo map */
		if (dispatch_hx_tempo_tool_call (_session, _event_loop, tool_name, root, id, hx_tempo_tool_response)) {
			return hx_tempo_tool_response;
		}
		std::string hx_region_edits_tool_response; /* Hypnomix: region edits */
		if (dispatch_hx_region_edits_tool_call (_session, _event_loop, tool_name, root, id, hx_region_edits_tool_response)) {
			return hx_region_edits_tool_response;
		}

		std::string hx_cue_capture_tool_response; /* Hypnomix: cue recording & capture */
		if (dispatch_hx_cue_capture_tool_call (_session, _event_loop, tool_name, root, id, hx_cue_capture_tool_response)) {
			return hx_cue_capture_tool_response;
		}

		std::string hx_latency_tool_response; /* Hypnomix: latency and buffer info */
		if (dispatch_hx_latency_tool_call (_session, _event_loop, tool_name, root, id, hx_latency_tool_response)) {
			return hx_latency_tool_response;
		}

		std::string hx_scenes_tool_response; /* Hypnomix: scenes */
		if (dispatch_hx_scenes_tool_call (_session, _event_loop, tool_name, root, id, hx_scenes_tool_response)) {
			return hx_scenes_tool_response;
		}

		std::string hx_solo_tool_response; /* Hypnomix: solo modes and listen */
		if (dispatch_hx_solo_tool_call (_session, _event_loop, tool_name, root, id, hx_solo_tool_response)) {
			return hx_solo_tool_response;
		}

		std::string hx_vca_tool_response; /* Hypnomix: VCA faders */
		if (dispatch_hx_vca_tool_call (_session, _event_loop, tool_name, root, id, hx_vca_tool_response)) {
			return hx_vca_tool_response;
		}

		std::string hx_capture_tool_response; /* Hypnomix: retroactive MIDI capture */
		if (dispatch_hx_capture_tool_call (_session, _event_loop, tool_name, root, id, hx_capture_tool_response)) {
			return hx_capture_tool_response;
		}

		std::string hx_inst_tool_response; /* Hypnomix: instrument tracks and SF2 loading */
		if (dispatch_hx_inst_tool_call (_session, _event_loop, tool_name, root, id, hx_inst_tool_response)) {
			return hx_inst_tool_response;
		}

		std::string hx_inline_display_response; /* Hypnomix: plug-in inline display */
		if (dispatch_hx_inline_display_tool_call (_session, _event_loop, tool_name, root, id, hx_inline_display_response)) {
			return hx_inline_display_response;
		}

		std::string hx_macro_tool_response; /* Hypnomix: macros */
		if (dispatch_hx_macro_tool_call (_session, _event_loop, tool_name, root, id, hx_macro_tool_response)) {
			return hx_macro_tool_response;
		}

		std::string hx_racks_tool_response; /* Hypnomix: serial racks */
		if (dispatch_hx_racks_tool_call (_session, _event_loop, tool_name, root, id, hx_racks_tool_response)) {
			return hx_racks_tool_response;
		}

		std::string hx_plugfile_tool_response; /* Hypnomix: plug-in files */
		if (dispatch_hx_plugfile_tool_call (_session, _event_loop, tool_name, root, id, hx_plugfile_tool_response)) {
			return hx_plugfile_tool_response;
		}

		std::string hx_sampler_tool_response; /* HypnoMix: sampler / LV2 property */
		if (dispatch_hx_sampler_tool_call (_session, _event_loop, tool_name, root, id, hx_sampler_tool_response)) {
			return hx_sampler_tool_response;
		}

		std::string hx_consolidate_tool_response; /* Hypnomix: consolidate */
		if (dispatch_hx_consolidate_tool_call (_session, _event_loop, tool_name, root, id, hx_consolidate_tool_response)) {
			return hx_consolidate_tool_response;
		}

		std::string hx_vkbd_tool_response; /* Hypnomix: virtual keyboard */
		if (dispatch_hx_vkbd_tool_call (_session, _event_loop, tool_name, root, id, hx_vkbd_tool_response)) {
			return hx_vkbd_tool_response;
		}

		std::string hx_pscan_tool_response; /* Hypnomix: plug-in scan */
		if (dispatch_hx_plugin_scan_tool_call (tool_name, root, id, hx_pscan_tool_response)) {
			return hx_pscan_tool_response;
		}

		std::string hx_freeze_tool_response; /* Hypnomix: track freeze */
		if (dispatch_hx_freeze_tool_call (_session, _event_loop, tool_name, root, id, hx_freeze_tool_response)) {
			return hx_freeze_tool_response;
		}

		std::string hx_midi_map_tool_response; /* Hypnomix: MIDI map */
		if (dispatch_hx_midi_map_tool_call (_session, _event_loop, tool_name, root, id, hx_midi_map_tool_response)) {
			return hx_midi_map_tool_response;
		}

		std::string hx_editor_response; /* Hypnomix: native plug-in editor windows */
		if (dispatch_hx_plugin_editor_tool_call (_session, _event_loop, tool_name, root, id, hx_editor_response)) {
			return hx_editor_response;
		}

		std::string hx_click_tool_response; /* Hypnomix: metronome click and count-in */
		if (dispatch_hx_click_tool_call (_session, _event_loop, tool_name, root, id, hx_click_tool_response)) {
			return hx_click_tool_response;
		}

		std::string hx_midi_preview_tool_response; /* Hypnomix: MIDI note preview */
		if (dispatch_hx_midi_preview_tool_call (_session, _event_loop, tool_name, root, id, hx_midi_preview_tool_response)) {
			return hx_midi_preview_tool_response;
		}

		std::string hx_session_files_tool_response; /* Hypnomix: session files and templates */
		if (dispatch_hx_session_files_tool_call (_session, _event_loop, tool_name, root, id, hx_session_files_tool_response)) {
			return hx_session_files_tool_response;
		}

		std::string hx_region_extras_tool_response; /* Hypnomix: region extras */
		if (dispatch_hx_region_extras_tool_call (_session, _event_loop, tool_name, root, id, hx_region_extras_tool_response)) {
			return hx_region_extras_tool_response;
		}

		std::string hx_time_tool_response; /* Hypnomix: insert/delete time */
		if (dispatch_hx_time_tool_call (_session, _event_loop, tool_name, root, id, hx_time_tool_response)) {
			return hx_time_tool_response;
		}

		std::string hx_presets_tool_response; /* Hypnomix: plug-in presets */
		if (dispatch_hx_presets_tool_call (_session, _event_loop, tool_name, root, id, hx_presets_tool_response)) {
			return hx_presets_tool_response;
		}

		std::string midi_region_tool_response;
		if (dispatch_midi_region_tool_call (_session, tool_name, root, id, midi_region_tool_response)) {
			return midi_region_tool_response;
		}

		return jsonrpc_error (id, -32602, "Unknown tool name");
	}

	return jsonrpc_error (id, -32601, "Method not found");
}

int
MCPHttpServer::callback (struct lws* wsi, enum lws_callback_reasons reason, void* user, void* in, size_t len)
{
	ClientContext& ctx = client (wsi);
	int            rc  = 0;

	switch (reason) {
		case LWS_CALLBACK_HTTP:
			rc = handle_http (wsi, ctx);
			break;
		case LWS_CALLBACK_HTTP_BODY:
			rc = handle_http_body (wsi, ctx, in, len);
			break;
		case LWS_CALLBACK_HTTP_BODY_COMPLETION:
			rc = handle_http_body_completion (wsi, ctx);
			break;
		case LWS_CALLBACK_HTTP_WRITEABLE:
			rc = handle_http_writeable (wsi, ctx);
			break;
		case LWS_CALLBACK_CLOSED:
		/* Hypnomix: these are enum values, not macros, so an #ifdef never saw them and HTTP closes went unseen */
		case LWS_CALLBACK_CLOSED_HTTP:
#if LWS_LIBRARY_VERSION_MAJOR >= 2
		case LWS_CALLBACK_WSI_DESTROY:
#endif
			hx_vkbd_send_panic (_session, wsi); /* notes this connection left on */
			erase_client (wsi);
			rc = 0;
			break;
#if ((LWS_LIBRARY_VERSION_MAJOR * 1000000) + (LWS_LIBRARY_VERSION_MINOR * 1000)) >= 2001000
		default:
			rc = lws_callback_http_dummy (wsi, reason, user, in, len);
			break;
#else
		default:
			rc = 0;
			break;
#endif
	}

	return rc;
}

int
MCPHttpServer::lws_callback (struct lws* wsi, enum lws_callback_reasons reason, void* user, void* in, size_t len)
{
	void*          ctx_userdata = lws_context_user (lws_get_context (wsi));
	MCPHttpServer* server       = static_cast<MCPHttpServer*> (ctx_userdata);
	if (!server) {
		return 0;
	}

	return server->callback (wsi, reason, user, in, len);
}
